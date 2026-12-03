#!/usr/bin/env python3
"""Install portable Online-Fix downloads without replacing a working game on failure."""
import argparse
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import shutil
import subprocess
import tempfile
import uuid

PASSWORD = 'online-fix.me'


def run_7z(program, args):
    result = subprocess.run([program, *args], stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                            text=True, errors='replace', timeout=3600)
    if result.returncode:
        raise ValueError(result.stderr.strip() or result.stdout[-2000:] or '7-Zip failed')
    return result.stdout


def validate_listing(listing):
    for block in re.split(r'\r?\n\s*\r?\n', listing.strip()):
        fields = dict(line.split(' = ', 1) for line in block.splitlines() if ' = ' in line)
        name = fields.get('Path', '')
        normal = name.replace('\\', '/')
        if not name or PurePosixPath(normal).is_absolute() or PureWindowsPath(name).drive or '..' in PurePosixPath(normal).parts:
            raise ValueError('Unsafe archive path: ' + name)
        attributes = fields.get('Attributes', '')
        if 'Symbolic Link' in fields or 'Hard Link' in fields or re.search(r'(?:^|\s)l[rwx-]{9}', attributes):
            raise ValueError('Archive links are not supported: ' + name)


def first_volume(path):
    name = path.name.lower()
    part = re.search(r'\.part(\d+)\.rar$', name)
    if part:
        return int(part.group(1)) == 1
    if re.search(r'\.(?:7z|zip)\.\d+$', name):
        return name.endswith('.001')
    return path.suffix.lower() in ('.rar', '.zip', '.7z')


def validate_tree(root):
    for current, dirs, files in os.walk(root, followlinks=False):
        for name in dirs + files:
            path = Path(current) / name
            if path.is_symlink():
                raise ValueError('Symbolic links are not supported: ' + str(path))
            if not path.is_dir() and not path.is_file():
                raise ValueError('Special files are not supported: ' + str(path))


def game_executables(root):
    excluded = ('crash', 'unins', 'setup', 'redist', 'dxsetup', 'steam.exe', 'steamclient')
    return [p for p in root.rglob('*') if p.is_file() and p.suffix.lower() == '.exe'
            and not any(token in p.name.lower() for token in excluded)]


def install(source, target):
    source, target = source.resolve(), target.resolve()
    if not source.exists():
        raise ValueError('Download does not exist')
    if source == target or source in target.parents or target in source.parents:
        raise ValueError('Download and installation must use separate directories')
    if target == Path(target.anchor) or target == Path.home():
        raise ValueError('Choose a dedicated game installation directory')
    if source.is_dir():
        validate_tree(source)
    candidates = [source] if source.is_file() else list(source.rglob('*'))
    archives = sorted(p for p in candidates if p.is_file() and first_volume(p)
                      and not any('fix repair' in part.lower() for part in p.relative_to(source.parent).parts))
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.corpagames-install-', dir=target.parent) as temp:
        stage = Path(temp) / 'game'
        stage.mkdir()
        if archives:
            program = shutil.which('7zz') or shutil.which('7z')
            if not program:
                raise ValueError('Install 7-Zip (7zz or 7z) to extract Online-Fix archives')
            for archive in archives:
                listing = run_7z(program, ['l', '-slt', '-ba', '-p' + PASSWORD, '--', str(archive)])
                validate_listing(listing)
                run_7z(program, ['x', '-y', '-p' + PASSWORD, '-o' + str(stage), '--', str(archive)])
        elif source.is_dir():
            shutil.copytree(source, stage, dirs_exist_ok=True)
        else:
            raise ValueError('No supported portable archive found')
        validate_tree(stage)
        if not game_executables(stage):
            raise ValueError('No game executable found; existing installation was preserved')
        backup = target.with_name(target.name + '.backup-' + uuid.uuid4().hex)
        had_target = target.exists()
        if had_target:
            target.rename(backup)
        try:
            stage.rename(target)
        except BaseException:
            if had_target:
                backup.rename(target)
            raise
        if had_target:
            shutil.rmtree(backup)
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('target', type=Path)
    args = parser.parse_args()
    try:
        print(install(args.source, args.target))
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
