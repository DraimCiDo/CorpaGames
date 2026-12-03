import json
import subprocess
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'sources' / 'common' / 'tools'))
import catalog_sync as sync
import igruha


class IgruhaTests(unittest.TestCase):
    def test_discovers_all_game_sitemaps_and_keeps_cyrillic_titles(self):
        root = b'<sitemapindex xmlns="http://www.sitemaps.org/schemas/sitemap/0.9"><sitemap><loc>https://itorrents-igruha.org/sitemap-games-1.xml</loc></sitemap><sitemap><loc>https://evil.test/sitemap-games-2.xml</loc></sitemap><sitemap><loc>https://itorrents-igruha.org/sitemap-pages.xml</loc></sitemap><sitemap><loc>https://itorrents-igruha.org/sitemap-games-2.xml</loc></sitemap></sitemapindex>'
        calls = []
        def fetch(url):
            calls.append(url)
            if url.endswith('sitemap.xml'):
                return root
            n = '1' if url.endswith('-1.xml') else '2'
            return f'<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9" xmlns:image="http://www.google.com/schemas/sitemap-image/1.1"><url><loc>https://itorrents-igruha.org/{n}-game.html</loc><lastmod>2026-12-01T10:00:00+02:00</lastmod><image:image><image:loc>https://itorrents-igruha.org/cover.jpg</image:loc><image:title>Игра {n}</image:title></image:image></url></urlset>'.encode()
        rows = igruha.discover(fetch)
        self.assertEqual(len(calls), 3)
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[igruha.BASE + '2-game.html']['title'], 'Игра 2')

    def test_resolves_primary_torrent_with_session_and_matching_attachment(self):
        url = igruha.BASE + '17934-hela.html'
        article = '''<h1>Hela: of Mice &amp; Magic</h1><time class="updated" datetime="2026-12-01T17:39:40+02:00"></time><a href="/engine/go.php?url=https%3A%2F%2Fstore.steampowered.com%2Fapp%2F3161310%2F">Steam</a><span class="size-line">Размер: 9.72 GB | RePack от Igruha</span><a class=torrent href="/?do=download&amp;id=10">Скачать</a><a class=torrent href="/?do=download&amp;id=11">Patch</a><b>Версия игры:</b> Build 27034156<br>'''.encode('cp1251')
        torrent = b'd8:announce14:udp://t.test/a4:infod6:lengthi12e4:name4:game12:piece lengthi4e6:pieces20:12345678901234567890ee'
        calls = []
        def fetch(target, referer):
            calls.append((target, referer))
            if target == url:
                return article
            if '/?do=' in target:
                return b'<a href="/engine/download.php?id=99">other</a><a href="/engine/download.php?id=10">Download</a>'
            self.assertEqual(target, igruha.BASE + 'engine/download.php?id=10')
            self.assertEqual(referer, igruha.BASE + '?do=download&id=10')
            return torrent
        row = igruha.read_article(url, fetch=fetch)
        self.assertEqual(row['steamAppId'], '3161310')
        self.assertEqual(row['version'], 'Build 27034156')
        self.assertEqual(row['installKind'], 1)
        self.assertFalse(row['needsOnlineFix'])
        self.assertTrue(row['uris'][0].startswith('magnet:?xt=urn%3Abtih%3A'))
        self.assertEqual(len(calls), 3)

    def test_announcement_has_no_download_and_clears_previous_payload(self):
        row = igruha.read_article(igruha.BASE + '83-gta-6.html',
            {'uris': ['magnet:?xt=old'], 'version': '1.0'}, fetch=lambda *a: b'<h1>GTA 6</h1>')
        self.assertEqual(row['uris'], [])
        self.assertEqual(row['version'], '')

    def test_empty_article_cannot_trigger_full_catalog_sync(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / 'resolved.json'
            result = subprocess.run([sys.executable, str(ROOT / 'sources/common/tools/catalog_sync.py'),
                '--source', 'igruha', '--article', '', '--output', str(out)],
                capture_output=True, timeout=5)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b'non-empty game URL', result.stderr)
            self.assertFalse(out.exists())
            self.assertFalse(out.with_suffix('.lock').exists())

    def test_article_overrides_legacy_page_alias(self):
        url = igruha.BASE + '23112-minecraft-dungeons-ii.html'
        row = igruha.read_article(url,
            {'articleUrl': igruha.BASE + '10-05-dead-rising-3-536.html'},
            fetch=lambda *a: b'<h1>Minecraft Dungeons 2 (II)</h1>')
        self.assertEqual(row['sourcePageUrl'], url)
        self.assertNotIn('articleUrl', row)

    def test_latest_full_distribution_keeps_its_own_version_and_kind(self):
        page = """<h1>Minecraft Dungeons 2 (II)</h1>
        <span class="size-line">Размер: 8.57 GB | RePack от Igruha</span>
        <a class=torrent href="/?do=download&amp;id=10">Download</a>
        Версия игры: Build 25041023<br>
        <span class="size-line">Размер: 9.92 GB (Build 26808837) | P2P</span>
        <a class=torrent href="/?do=download&amp;id=20">Download</a>
        <span class="size-line">Размер: 1 GB (Build 99999999) | Patch</span>
        <a class=torrent href="/?do=download&amp;id=30">Patch</a>""".encode('cp1251')
        torrent = b'd4:infod6:lengthi12e4:name4:game12:piece lengthi4e6:pieces20:12345678901234567890ee'
        def fetch(url, referer):
            if url.endswith('.html'):
                return page
            self.assertIn('id=20', url)
            return torrent
        row = igruha.read_article(igruha.BASE + '23112-minecraft-dungeons-ii.html', fetch=fetch)
        self.assertEqual(row['version'], 'Build 26808837')
        self.assertEqual(row['installKind'], 0)
        self.assertEqual(len(row['uris']), 1)

    def test_patch_only_page_is_not_a_full_game_download(self):
        page = b'<h1>Game</h1><span class="size-line">1 GB Build 99 | Patch</span><a class=torrent href="/?do=download&amp;id=1">Patch</a>'
        row = igruha.read_article(igruha.BASE + '1-game.html', fetch=lambda *a: page)
        self.assertEqual(row['uris'], [])

    def test_browser_gate_is_not_treated_as_torrent(self):
        with self.assertRaises(ValueError):
            igruha.public_torrent(igruha.BASE + '?do=download&id=1', igruha.BASE,
                lambda *a: b'<html>Please complete verification</html>')

    def test_rejects_foreign_game_and_download_urls(self):
        with self.assertRaises(ValueError):
            igruha.read_article('https://evil.test/1-game.html')
        page = igruha.Article('<h1>Game</h1><a class=torrent href="https://evil.test/a.torrent">Download</a>')
        self.assertEqual(page.downloads, [])

    def test_refresh_reconciles_sitemap_without_crawling_articles(self):
        url = igruha.BASE + '1-game.html'
        row = {'id': 'igruha-1', 'title': 'Game', 'sourcePageUrl': url, 'uris': [], 'version': ''}
        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / 'catalog.json'
            with patch.object(igruha, 'discover', return_value={url: row}), \
                    patch.object(igruha, 'read_article', side_effect=AssertionError('no crawl')):
                sync.sync('igruha', out)
            result = json.loads(out.read_text())
            self.assertEqual(result['sync']['entries'], 1)
            self.assertEqual(result['entries'][0]['title'], 'Game')
            with patch.object(igruha, 'discover', side_effect=AssertionError('fresh cache')):
                sync.sync('igruha', out)


if __name__ == '__main__':
    unittest.main()
