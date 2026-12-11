#!/usr/bin/env python3
import argparse
import fnmatch
import json
import os
import pathlib
import re
import shutil
import subprocess
import tarfile
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parents[2]
# These libraries belong to the host's libc and graphics-driver installation.
HOST_LIBRARIES = ['ld-linux*', 'libc.so.*', 'libm.so.*', 'libpthread.so.*', 'libdl.so.*',
    'librt.so.*', 'libresolv.so.*', 'libutil.so.*', 'libnss_*.so.*',
    'libGL.so.*', 'libEGL.so.*', 'libGLX.so.*', 'libGLdispatch.so.*',
    'libvulkan.so.*', 'libdrm*.so.*', 'libgbm.so.*', 'libcuda*.so.*', 'libnvidia*.so.*']

def elf_files(root):
    for path in pathlib.Path(root).rglob('*'):
        if path.is_file() and not path.is_symlink():
            with path.open('rb') as f:
                if f.read(4) == b'\x7fELF':
                    yield path

def stage(build, appdir, tools, qt):
    if appdir.exists():
        shutil.rmtree(appdir)
    bindir = appdir / 'usr/bin'
    libdir = appdir / 'usr/lib'
    helpers = appdir / 'usr/helpers'
    share = appdir / 'usr/share/corpagames'
    for p in [bindir, libdir, helpers, share, appdir/'usr/host-tools']:
        p.mkdir(parents=True, exist_ok=True)
    shutil.copy2(build/'arachnel_app', bindir/'arachnel_app')
    shutil.copytree(build/'plugins', bindir/'plugins', ignore=shutil.ignore_patterns('__pycache__', '*.pyc'))
    shutil.copytree(build/'qml_modules', bindir/'qml_modules')
    roots = [build, pathlib.Path(os.environ.get('FETCHCONTENT_BASE_DIR', ROOT/'.cache/fetchcontent'))]
    material = next(p for base in roots if base.exists() for p in base.rglob('libqml_material.so'))
    shutil.copy2(material, libdir/material.name)
    shutil.copytree(qt/'qml', appdir/'usr/qml', symlinks=False,
                    ignore=shutil.ignore_patterns('QtQuick3D'))
    plugin_root = appdir/'usr/plugins'
    for name in ['platforminputcontexts', 'imageformats', 'iconengines', 'tls', 'networkinformation',
                 'xcbglintegrations', 'wayland-graphics-integration-client', 'wayland-shell-integration',
                 'wayland-decoration-client']:
        if (qt/'plugins'/name).exists():
            shutil.copytree(qt/'plugins'/name, plugin_root/name)
    for name in ['libqxcb.so', 'libqoffscreen.so', 'libqminimal.so', 'libqwayland-egl.so', 'libqwayland-generic.so']:
        src = qt/'plugins/platforms'/name
        if src.exists():
            (plugin_root/'platforms').mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, plugin_root/'platforms'/name)
    sqlite = qt/'plugins/sqldrivers/libqsqlite.so'
    (plugin_root/'sqldrivers').mkdir(parents=True, exist_ok=True)
    shutil.copy2(sqlite, plugin_root/'sqldrivers'/sqlite.name)
    multimedia = qt/'plugins/multimedia/libffmpegmediaplugin.so'
    if multimedia.exists():
        (plugin_root/'multimedia').mkdir(parents=True, exist_ok=True)
        shutil.copy2(multimedia, plugin_root/'multimedia'/multimedia.name)
    with tarfile.open(tools/'python') as archive:
        archive.extractall(appdir/'usr')
    python = appdir/'usr/python'
    for pattern in ['lib/python*/test', 'lib/python*/tkinter', 'lib/python*/idlelib',
                    'lib/python*/ensurepip', 'lib/python*/site-packages', 'lib/python*/lib-dynload/_tkinter*',
                    'lib/python*/lib-dynload/_test*']:
        for path in python.glob(pattern):
            if path.is_dir(): shutil.rmtree(path)
            else: path.unlink()
    for directory in [helpers, appdir/'usr/host-tools']:
        shutil.copy2(ROOT/'packaging/linux/python3', directory/'python3')
        (directory/'python3').chmod(0o755)
    (helpers/'python').symlink_to('python3')
    seven = tools/'sevenzip-extracted'
    seven.mkdir(exist_ok=True)
    with tarfile.open(tools/'sevenzip') as archive:
        archive.extractall(seven)
    shutil.copy2(seven/'7zzs', helpers/'7zzs')
    for name in ['7z', '7zz', '7za']:
        (helpers/name).symlink_to('7zzs')
    for name in ['unzip', 'tar', 'xz', 'gzip', 'bzip2', 'zstd']:
        shutil.copy2(shutil.which(name), helpers/name)
    shutil.copy2(ROOT/'packaging/linux/xdg-open', helpers/'xdg-open')
    (helpers/'xdg-open').chmod(0o755)
    shutil.copy2('/etc/ssl/certs/ca-certificates.crt', share/'ca-certificates.crt')
    (bindir/'qt.conf').write_text('[Paths]\nPrefix=..\nPlugins=plugins\nQmlImports=qml\nQml2Imports=qml\n')
    shutil.copy2(ROOT/'packaging/linux/arachnel.desktop', appdir/'corpagames.desktop')
    shutil.copy2(ROOT/'resources/icons/png/256.png', appdir/'arachnel.png')
    for name in ['VERSION', 'README.md', 'THIRD_PARTY.md']:
        shutil.copy2(ROOT/name, share/name)
    licenses = appdir/'usr/share/licenses'
    licenses.mkdir(parents=True, exist_ok=True)
    for root in roots:
        if root.exists():
            for path in root.glob('**/qml_material-src/LICENSE*'):
                shutil.copy2(path, licenses/('QmlMaterial-'+path.name))
    for path in seven.rglob('License.txt'):
        shutil.copy2(path, licenses/'7-Zip-License.txt')
    for name in ['LGPL-3.0-only.txt', 'GPL-3.0-only.txt', 'Qt-GPL-exception-1.0.txt']:
        url = 'https://raw.githubusercontent.com/qt/qtbase/v6.8.3/LICENSES/'+name
        with urllib.request.urlopen(url, timeout=60) as source:
            (licenses/('Qt-'+name)).write_bytes(source.read())
    for name in ['tar', 'unzip']:
        path = pathlib.Path('/usr/share/doc')/name/'copyright'
        if path.exists(): shutil.copy2(path, licenses/(name+'-copyright'))
    shutil.copy2(ROOT/'packaging/linux/AppRun', appdir/'AppRun')
    (appdir/'AppRun').chmod(0o755)

def finalize(appdir, qt):
    libdir = appdir/'usr/lib'
    # Qt Multimedia ships an optional Quick3D spatial-audio module we don't use.
    shutil.rmtree(appdir/'usr/qml/QtQuick3D', ignore_errors=True)
    for path in libdir.glob('libQt6Quick3D*'):
        path.unlink()
    env = os.environ.copy()
    env['LD_LIBRARY_PATH'] = str(libdir)+':'+str(qt/'lib')
    env.pop('LD_PRELOAD', None)
    missing = set()
    packages = set()
    for iteration in range(8):
        copied = 0
        missing.clear()
        for path in list(elf_files(appdir/'usr')):
            result = subprocess.run(['ldd', str(path)], env=env, text=True, capture_output=True)
            for line in result.stdout.splitlines():
                if '=> not found' in line:
                    missing.add(str(path.relative_to(appdir))+': '+line.strip())
                match = re.match(r'\s*(\S+) => (/\S+)', line)
                if not match: continue
                name, location = match.groups()
                if any(fnmatch.fnmatch(name, p) for p in HOST_LIBRARIES): continue
                source = pathlib.Path(location)
                if source.is_relative_to(appdir) or (libdir/name).exists(): continue
                shutil.copy2(source.resolve(), libdir/name)
                copied += 1
                owner = subprocess.run(['dpkg-query', '-S', str(source)], capture_output=True, text=True)
                for owner_line in owner.stdout.splitlines():
                    packages.add(owner_line.split(': ')[0].split(':')[0])
        if not copied: break
    if missing:
        raise RuntimeError('Unresolved dependencies: '+', '.join(sorted(missing)))
    for package in packages:
        notice = pathlib.Path('/usr/share/doc')/package/'copyright'
        if notice.exists():
            shutil.copy2(notice, appdir/'usr/share/licenses'/(package+'-copyright'))
    for path in elf_files(appdir/'usr'):
        old = subprocess.run(['patchelf', '--print-rpath', str(path)], capture_output=True, text=True)
        if old.returncode: continue
        relative = os.path.relpath(libdir, path.parent)
        parts = ['$ORIGIN', '$ORIGIN/'+relative]
        parts += [p for p in old.stdout.strip().split(':') if p.startswith('$ORIGIN')]
        subprocess.run(['patchelf', '--set-rpath', ':'.join(dict.fromkeys(parts)), str(path)], check=True)
    # Explicitly remove any graphics or libc files linuxdeploy may have copied.
    for path in list(libdir.iterdir()):
        if any(fnmatch.fnmatch(path.name, p) for p in HOST_LIBRARIES):
            path.unlink()
    maximum = (0,)
    cpp = libdir/'libstdc++.so.6'
    if cpp.exists():
        text = subprocess.check_output(['readelf', '--version-info', str(cpp)], text=True)
        versions = [tuple(map(int, v.split('.'))) for v in re.findall(r'GLIBCXX_(\d+(?:\.\d+)+)', text)]
        if versions:
            required = 'GLIBCXX_'+'.'.join(map(str, max(versions)))
            (appdir/'usr/share/corpagames/libstdcxx-version').write_text(required+'\n')
    for path in elf_files(appdir/'usr'):
        text = subprocess.check_output(['readelf', '--version-info', str(path)], text=True, stderr=subprocess.DEVNULL)
        versions = [tuple(map(int, value.split('.'))) for value in re.findall(r'GLIBC_(\d+(?:\.\d+)+)', text)]
        if versions:
            value = max(versions)
            maximum = max(maximum, value)
            if value > (2, 35): raise RuntimeError(f'{path} requires glibc {value}, above 2.35')
    report = {'commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip(),
              'qt_version': subprocess.check_output([str(qt/'bin/qmake'), '-query', 'QT_VERSION'], text=True).strip(),
              'version': (ROOT/'VERSION').read_text().strip(),
              'minimum_glibc': '.'.join(map(str, maximum)), 'elf_files': len(list(elf_files(appdir/'usr'))),
              'plugins': [p.name for p in (appdir/'usr/bin/plugins').iterdir() if (p/'plugin.json').exists()]}
    (appdir/'usr/share/corpagames/build-report.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report))

if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('action', choices=['stage', 'finalize'])
    parser.add_argument('--build', type=pathlib.Path)
    parser.add_argument('--appdir', type=pathlib.Path, required=True)
    parser.add_argument('--tools', type=pathlib.Path)
    parser.add_argument('--qt', type=pathlib.Path, required=True)
    args = parser.parse_args()
    if args.action == 'stage': stage(args.build, args.appdir, args.tools, args.qt)
    else: finalize(args.appdir, args.qt)
