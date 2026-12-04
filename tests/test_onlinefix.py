import hashlib
import importlib.util
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
import urllib.parse

ROOT = Path(__file__).resolve().parents[1]

def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'sources' / 'onlinefix' / 'tools' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

catalog = load('catalog')
installer = load('install')

class CatalogTests(unittest.TestCase):
    def test_hash_uses_original_info_bytes(self):
        info = b'd4:name8:game.exe6:lengthi12e6:pieces20:12345678901234567890e'
        data = b'd8:announce14:https://t.test4:info' + info + b'e'
        magnet, size = catalog.decode_torrent(data)
        params = urllib.parse.parse_qs(urllib.parse.urlsplit(magnet).query)
        self.assertEqual(params['xt'], ['urn:btih:' + hashlib.sha1(info).hexdigest()])
        self.assertEqual(params['tr'], ['https://t.test'])
        self.assertEqual(size, 12)

    def test_windows_1251_page(self):
        source = '<meta charset="windows-1251"><h1 id="news-title">Игра по сети</h1>'
        page = catalog.Links(catalog.decode_page(source.encode('windows-1251')))
        self.assertEqual(page.title, 'Игра по сети')

    def test_invalid_torrent(self):
        for data in (b'<html>login</html>', b'd4:infodee', b'd4:info999:x'):
            with self.subTest(data=data), self.assertRaises((ValueError, IndexError)):
                catalog.decode_torrent(data)

    def test_listing_ignores_external_links_and_duplicates(self):
        url = '/games/sandbox/123-game.html'
        source = f'<a href="{url}">A</a><a href="{url}">B</a><a href="https://evil.test{url}">C</a>'
        self.assertEqual(catalog.article_urls(source), ['https://online-fix.me' + url])

class InstallerTests(unittest.TestCase):
    def test_archive_path_and_link_rejection(self):
        for name in ('../game.exe', '/game.exe', 'C:\\game.exe', '..\\game.exe'):
            with self.subTest(name=name), self.assertRaises(ValueError):
                installer.validate_listing('Path = ' + name + '\nSize = 1')
        for extra in ('Symbolic Link = /tmp', 'Hard Link = ../x', 'Attributes = A lrwxrwxrwx'):
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                installer.validate_listing('Path = a\n' + extra)
        installer.validate_listing('Path = Game/game.exe\nSize = 12\nAttributes = A -rw-r--r--')

    def test_multipart(self):
        for path, first in (
                ('Game.part01.rar', 'Game.part01.rar'), ('Game.part1.rar', 'Game.part1.rar'),
                ('Game.part02.rar', 'Game.part01.rar'), ('Game.7z.002', 'Game.7z.001'),
                ('Game.zip.002', 'Game.zip.001'), ('Game.r00', 'Game.rar'), ('Game.zip', 'Game.zip')):
            with self.subTest(path=path):
                self.assertEqual(installer.first_volume_name(Path(path)), first)

    def test_missing_first_volume_keeps_existing_game(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            download, target = root / 'download', root / 'installed'
            download.mkdir()
            target.mkdir()
            (download / 'Game.part02.rar').write_bytes(b'volume')
            (target / 'game.exe').write_bytes(b'old')
            with self.assertRaisesRegex(ValueError, 'first archive volume'):
                installer.install(download, target)
            self.assertEqual((target / 'game.exe').read_bytes(), b'old')

    def test_failed_install_keeps_existing_game(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            source, target = root / 'download', root / 'installed'
            source.mkdir(); target.mkdir()
            (source / 'readme.txt').write_text('no executable')
            (target / 'save.dat').write_text('keep')
            with self.assertRaises(ValueError):
                installer.install(source, target)
            self.assertEqual((target / 'save.dat').read_text(), 'keep')

    def test_nested_target_rejected(self):
        with tempfile.TemporaryDirectory() as temp:
            source = Path(temp) / 'download'; source.mkdir()
            with self.assertRaises(ValueError):
                installer.install(source, source / 'installed')

    @unittest.skipUnless(shutil.which('7z') or shutil.which('7zz'), '7-Zip required')
    def test_password_archive_install_and_replace(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            game = root / 'payload'; game.mkdir()
            (game / 'game.exe').write_bytes(b'MZ-test-fixture')
            download, target = root / 'download', root / 'installed'
            download.mkdir(); target.mkdir()
            (target / 'old.exe').write_text('old')
            program = shutil.which('7zz') or shutil.which('7z')
            subprocess.run([program, 'a', '-p' + installer.PASSWORD,
                            str(download / 'Game.7z'), str(game / 'game.exe')],
                           check=True, stdout=subprocess.DEVNULL)
            installer.install(download, target)
            self.assertEqual((target / 'game.exe').read_bytes(), b'MZ-test-fixture')
            self.assertFalse((target / 'old.exe').exists())
            self.assertFalse(list(root.glob('installed.backup-*')))

    @unittest.skipUnless(shutil.which('7z') or shutil.which('7zz'), '7-Zip required')
    def test_install_from_second_archive_volume(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            download = root / 'download'
            download.mkdir()
            payload = b'MZ' + b'x' * 65536
            (root / 'game.exe').write_bytes(payload)
            program = shutil.which('7zz') or shutil.which('7z')
            subprocess.run([program, 'a', '-p' + installer.PASSWORD, '-mx=0', '-v16k',
                            str(download / 'Game.7z'), str(root / 'game.exe')],
                           check=True, stdout=subprocess.DEVNULL)
            (download / 'unrelated.rar').write_bytes(b'not an archive')
            target = installer.install(download / 'Game.7z.002', root / 'installed')
            self.assertEqual((target / 'game.exe').read_bytes(), payload)

if __name__ == '__main__':
    unittest.main()
