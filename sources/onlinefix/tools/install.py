#!/usr/bin/env python3
"""Install portable Online-Fix downloads without replacing a working game on failure."""
import argparse
import os
from pathlib import Path, PurePosixPath, PureWindowsPath
import re
import shutil
import subprocess
import tempfile
from typing import NamedTuple
import uuid

PASSWORD = 'online-fix.me'


def seven_zip_executable():
    program = shutil.which('7zz') or shutil.which('7z')
    if program:
        return program
    if os.name == 'nt' and (program_files := os.environ.get('ProgramFiles')):
        installed = Path(program_files) / '7-Zip' / '7z.exe'
        if installed.is_file():
            return str(installed)
    return None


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
        if fields.get('Symbolic Link') or fields.get('Hard Link') or re.search(r'(?:^|\s)l[rwx-]{9}', attributes):
            raise ValueError('Archive links are not supported: ' + name)


class ArchiveVolume(NamedTuple):
    kind: str
    prefix: str
    suffix: str
    number: int
    width: int = 0

    @property
    def family(self):
        if self.kind == 'single':
            return self.kind, self.prefix, self.suffix
        return self.kind, self.prefix.casefold(), self.suffix.casefold()

    def name_for(self, index):
        if self.kind == 'single':
            return self.prefix
        if self.kind == 'legacy-rar':
            return self.prefix + (self.suffix if index == 1 else f'.r{index - 2:02d}')
        return self.prefix + str(index).zfill(self.width) + self.suffix


def archive_volume(name):
    part = re.fullmatch(r'(.+\.part)([0-9]+)(\.rar)', name, re.IGNORECASE)
    if part:
        prefix, number, extension = part.groups()
        return ArchiveVolume('numbered', prefix, extension, int(number), len(number))
    part = re.fullmatch(r'(.+\.(?:7z|zip)\.)([0-9]{3,})', name, re.IGNORECASE)
    if part:
        prefix, number = part.groups()
        return ArchiveVolume('numbered', prefix, '', int(number), len(number))
    legacy = re.fullmatch(r'(.+)\.r([0-9]{2})', name, re.IGNORECASE)
    if legacy:
        return ArchiveVolume('legacy-rar', legacy[1], '.rar', int(legacy[2]) + 2)
    if name.lower().endswith('.rar'):
        return ArchiveVolume('legacy-rar', name[:-4], name[-4:], 1)
    if name.lower().endswith(('.zip', '.7z')):
        return ArchiveVolume('single', name, '', 1)
    return None


def first_volume_name(path):
    volume = archive_volume(path.name)
    return volume.name_for(1) if volume else None


def archive_entries(source):
    selected = archive_volume(source.name) if source.is_file() else None
    if source.is_file() and not selected:
        return []
    candidates = source.parent.iterdir() if selected else source.rglob('*')
    groups = {}
    for path in candidates:
        if path.is_dir() or any('fix repair' in part.lower() for part in path.relative_to(source.parent).parts):
            continue
        volume = archive_volume(path.name)
        if volume is None or (selected and selected.family != volume.family):
            continue
        groups.setdefault((path.parent, volume.family), []).append((volume, path))
    entries = []
    for members in groups.values():
        members.sort(key=lambda member: member[0].number)
        first, entry = members[0]
        for expected, (volume, path) in enumerate(members, 1):
            name = first.name_for(expected)
            if volume.number > expected:
                message = 'Missing first archive volume: ' if expected == 1 else 'Missing archive volume: '
                raise ValueError(message + name)
            if (volume.number != expected or path.name.casefold() != name.casefold()
                    or path.is_symlink() or not path.is_file() or path.stat().st_size == 0):
                raise ValueError('Invalid archive volume: ' + path.name)
        entries.append(entry)
    return sorted(entries)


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
    archives = archive_entries(source)
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='.corpagames-install-', dir=target.parent) as temp:
        stage = Path(temp) / 'game'
        stage.mkdir()
        if archives:
            program = seven_zip_executable()
            if not program:
                raise ValueError('Install 7-Zip (7zz or 7z) to extract Online-Fix archives')
            for archive in archives:
                listing = run_7z(program, ['l', '-slt', '-ba', '-p' + PASSWORD, '--', str(archive)])
                validate_listing(listing)
                if archive_volume(archive.name).kind != 'single':
                    run_7z(program, ['t', '-p' + PASSWORD, '--', str(archive)])
            for archive in archives:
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
