#!/usr/bin/env python3
import hashlib
import json
import pathlib
import sys
import urllib.request

def fetch_tools(directory):
    directory = pathlib.Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    manifest = json.loads(pathlib.Path(__file__).with_name('appimage-dependencies.json').read_text())
    for name, item in manifest.items():
        path = directory / name
        if path.exists() and hashlib.sha256(path.read_bytes()).hexdigest() == item['sha256']:
            continue
        temporary = path.with_suffix('.download')
        request = urllib.request.Request(item['url'], headers={'User-Agent': 'CorpaGames-build'})
        with urllib.request.urlopen(request, timeout=180) as source, temporary.open('wb') as out:
            while data := source.read(1024 * 1024):
                out.write(data)
        if hashlib.sha256(temporary.read_bytes()).hexdigest() != item['sha256']:
            temporary.unlink()
            raise RuntimeError(f'Checksum mismatch: {name}')
        temporary.replace(path)
        path.chmod(0o755)

if __name__ == '__main__':
    fetch_tools(sys.argv[1])
