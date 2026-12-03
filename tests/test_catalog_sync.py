import importlib.util
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'sources' / 'common' / 'tools'))
import catalog_sync as sync

class FullCatalogTests(unittest.TestCase):
    def test_discovers_every_onlinefix_page(self):
        calls = []
        def page(url):
            calls.append(url)
            n = 1 if url == sync.catalog.BASE else int(url.rstrip('/').split('/')[-1])
            return f'<a href="/page/110/">110</a><a href="/games/arcade/{1000+n}-game.html">Game {n} по сети</a>'
        rows = sync.discover_onlinefix(page)
        self.assertEqual(len(rows), 110)
        self.assertEqual(len(calls), 110)
        self.assertEqual(rows[sync.catalog.BASE + 'games/arcade/1110-game.html']['title'], 'Game 110')

    def test_freetp_sitemap_filters_non_games(self):
        root = b'<sitemapindex xmlns="http://www.sitemaps.org/schemas/sitemap/0.9"><sitemap><loc>https://freetp.org/news_pages.xml</loc></sitemap></sitemapindex>'
        news = b'<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9"><url><loc>https://freetp.org/po-seti/7434-hela.html</loc><lastmod>2026-12-01</lastmod></url><url><loc>https://freetp.org/news/12-ignore.html</loc></url></urlset>'
        result = sync.discover_freetp(lambda url: root if url.endswith('sitemap.xml') else news)
        self.assertEqual(result, {'https://freetp.org/po-seti/7434-hela.html': '2026-12-01'})

    def test_full_sync_keeps_seed_links_and_reuses_fresh_cache(self):
        url = 'https://freetp.org/po-seti/123-game.html'
        seed = {'title': 'Game', 'articleUrl': url, 'uploadDate': '2026-12-01', 'uris': ['magnet:?xt=abc']}
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / 'catalog.json'
            with patch.object(sync.catalog, 'fetch', return_value=json.dumps({'downloads': [seed]}).encode()), \
                 patch.object(sync, 'discover_freetp', return_value={url: '2026-12-01'}), \
                 patch.object(sync, 'freetp_article', side_effect=lambda u,p,d: p):
                sync.sync('freetp', output)
            result = json.loads(output.read_text())
            self.assertEqual(result['entries'][0]['uris'], ['magnet:?xt=abc'])
            self.assertEqual(result['sync']['phase'], 'complete')
            with patch.object(sync.catalog, 'fetch', side_effect=AssertionError('fresh cache must be offline')):
                sync.sync('freetp', output)

    def test_transient_article_error_retains_previous_links(self):
        url = 'https://freetp.org/po-seti/123-game.html'
        seed = {'title': 'Game', 'articleUrl': url, 'uris': ['magnet:?xt=abc']}
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / 'catalog.json'
            with patch.object(sync.catalog, 'fetch', return_value=json.dumps({'downloads': [seed]}).encode()), \
                 patch.object(sync, 'discover_freetp', return_value={url: '2026-12-01'}), \
                 patch.object(sync, 'freetp_article', side_effect=TimeoutError('offline')):
                sync.sync('freetp', output)
            result = json.loads(output.read_text())
            self.assertEqual(result['entries'][0]['uris'], ['magnet:?xt=abc'])
            self.assertEqual(result['sync']['failed'], 1)

    def test_new_page_version_does_not_relabel_old_torrent(self):
        source = '<h1>Game по сети</h1><a href="/getfile-1">Game v2.0.0.torrent</a>'
        previous = {'id': 'freetp-game', 'title': 'Game', 'version': '1.0.0', 'uris': ['magnet:?xt=old']}
        with patch.object(sync, 'page', return_value=source):
            row = sync.freetp_article('https://freetp.org/po-seti/1-game.html', previous, '2026-12-03')
        self.assertEqual(row['version'], '2.0.0')
        self.assertEqual(row['uris'], [])

    def test_mismatched_payload_is_not_advertised_as_new_version(self):
        row = {'id': 'game', 'version': '1.10', 'uris': ['magnet:?xt=abc&dn=Game+v1.1']}
        self.assertEqual(sync.verified_payload(row)['uris'], [])
        row['uris'] = ['magnet:?xt=abc&dn=Game+v1.10.0']
        self.assertEqual(sync.verified_payload(row)['uris'], row['uris'])

    def test_gate_is_not_treated_as_a_torrent(self):
        source = '<h1>Hela: of Mice &amp; Magic играть по сети</h1><a href="/getfile-21082">Hela v1.2.0.28735.torrent</a><a href="https://store.steampowered.com/app/3161310/">Steam</a>'
        with patch.object(sync, 'page', return_value=source):
            row = sync.freetp_article('https://freetp.org/po-seti/7434-hela.html')
        self.assertEqual(row['steamAppId'], '3161310')
        self.assertEqual(row['version'], '1.2.0.28735')
        self.assertEqual(row['uris'], [])

if __name__ == '__main__':
    unittest.main()
