"""Igruha sitemap discovery and public torrent resolution."""
import html
import http.cookiejar
from html.parser import HTMLParser
import re
import urllib.parse
import urllib.request
import xml.etree.ElementTree as ET

import catalog

BASE = 'https://itorrents-igruha.org/'
HOST = 'itorrents-igruha.org'
NS = {'s': 'http://www.sitemaps.org/schemas/sitemap/0.9',
      'i': 'http://www.google.com/schemas/sitemap-image/1.1'}


def game_url(url):
    p = urllib.parse.urlsplit(url)
    return p.scheme == 'https' and p.hostname == HOST and bool(re.fullmatch(r'/\d+-[^/]+\.html', p.path))


def discover(fetch=catalog.fetch):
    root = ET.fromstring(fetch(BASE + 'sitemap.xml'))
    maps = [n.text for n in root.findall('s:sitemap/s:loc', NS)
            if urllib.parse.urlsplit(n.text).hostname == HOST
            and re.fullmatch(r'/sitemap-games-\d+\.xml', urllib.parse.urlsplit(n.text).path)]
    if not maps or len(maps) > 100:
        raise ValueError('Game sitemaps missing or unexpectedly large')
    entries = {}
    for url in maps:
        for node in ET.fromstring(fetch(url)).findall('s:url', NS):
            target = node.findtext('s:loc', '', NS)
            title = node.findtext('i:image/i:title', '', NS).strip()
            if not game_url(target) or not title:
                continue
            number = re.search(r'/(\d+)-', target).group(1)
            entries[target] = {'id': 'igruha-' + number, 'title': title,
                'sourcePageUrl': target, 'coverUrl': node.findtext('i:image/i:loc', '', NS),
                'version': '', 'uploadDate': node.findtext('s:lastmod', '', NS),
                'uris': [], 'installKind': 0, 'needsOnlineFix': False}
    if not entries:
        raise ValueError('No games found in the Igruha sitemaps')
    return entries


class Article(HTMLParser):
    def __init__(self, source):
        super().__init__(convert_charrefs=True)
        self.heading = False
        self.title = ''
        self.modified = ''
        self.size = ''
        self.in_size = False
        self.cover = ''
        self.downloads = []
        self.feed(source)

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        classes = a.get('class', '').split()
        if tag == 'h1':
            self.heading = True
        if tag == 'time' and 'updated' in classes:
            self.modified = a.get('datetime', '')
        if tag == 'span' and 'size-line' in classes:
            self.in_size = True
        if tag == 'meta' and a.get('property') == 'og:image':
            self.cover = a.get('content', '')
        if tag == 'a' and 'torrent' in classes and a.get('href'):
            url = urllib.parse.urljoin(BASE, a['href'])
            p = urllib.parse.urlsplit(url)
            q = urllib.parse.parse_qs(p.query)
            if p.scheme == 'https' and p.hostname == HOST and (
                    p.path.lower().endswith('.torrent') or
                    (q.get('do') == ['download'] and q.get('id', [''])[0].isdigit())):
                self.downloads.append(url)

    def handle_endtag(self, tag):
        if tag == 'h1':
            self.heading = False
        if tag == 'span':
            self.in_size = False

    def handle_data(self, data):
        if self.heading:
            self.title += data
        if self.in_size:
            self.size += data


class Session:
    def __init__(self):
        self.opener = urllib.request.build_opener(
            urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))

    def fetch(self, url, referer=BASE):
        if urllib.parse.urlsplit(url).scheme != 'https' or urllib.parse.urlsplit(url).hostname != HOST:
            raise ValueError('Unexpected Igruha download host')
        catalog.wait_for_host(url)
        request = urllib.request.Request(url, headers={
            'User-Agent': 'CorpaGames/0.1 (Arachnel source plugin)', 'Referer': referer})
        with self.opener.open(request, timeout=15) as response:
            data = response.read(catalog.LIMIT + 1)
        if len(data) > catalog.LIMIT:
            raise ValueError('Response exceeds torrent metadata limit')
        return data


def public_torrent(url, referer, fetch):
    data = fetch(url, referer)
    if data.startswith(b'd'):
        return catalog.decode_torrent(data)
    # The public download page carries the same attachment id to its final link.
    attachment = urllib.parse.parse_qs(urllib.parse.urlsplit(url).query).get('id', [''])[0]
    for link in catalog.Links(catalog.decode_page(data)).links:
        target = urllib.parse.urljoin(url, link)
        parsed = urllib.parse.urlsplit(target)
        if (parsed.scheme == 'https' and parsed.hostname == HOST
                and parsed.path == '/engine/download.php' and attachment.isdigit()
                and urllib.parse.parse_qs(parsed.query).get('id') == [attachment]):
            return catalog.decode_torrent(fetch(target, url))
    raise ValueError('No public torrent file; open the game page in a browser')


def release_version(value):
    value = value.strip()
    build = re.fullmatch(r'Build\s+(\d+)', value, re.I)
    if build:
        return 'build', (int(build.group(1)),)
    version = re.fullmatch(r'v?(\d+(?:\.\d+)+)', value, re.I)
    if version:
        return 'version', tuple(int(x) for x in version.group(1).split('.'))
    return '', ()


def download_options(source):
    spans = list(re.finditer(r'<span\b[^>]*class=["\']size-line["\'][^>]*>', source, re.I))
    options = []
    for i, span in enumerate(spans):
        block = source[span.start():spans[i + 1].start() if i + 1 < len(spans) else len(source)]
        parsed = Article(block)
        if not parsed.downloads or re.search(r'\bpatch\b|патч|только обновление', parsed.size, re.I):
            continue
        plain = html.unescape(re.sub(r'<[^>]+>', ' ', block))
        version = re.search(r'\b(Build\s+\d+)\b', parsed.size, re.I)
        if not version:
            version = re.search(r'\bv(\d+(?:\.\d+)*)', parsed.size, re.I)
        if not version:
            version = re.search(r'Версия игры\s*:\s*((?:Build\s+)?[\w.+-]+)', plain, re.I)
        options.append({'url': parsed.downloads[0], 'size': parsed.size,
                        'version': version.group(1).strip() if version else ''})
    return options


def latest_download(options):
    chosen = options[0]
    for option in options[1:]:
        kind, version = release_version(option['version'])
        old_kind, old_version = release_version(chosen['version'])
        if kind and kind == old_kind and version > old_version:
            chosen = option
    return chosen


def read_article(url, previous=None, fetch=None):
    if not game_url(url):
        raise ValueError('Invalid Igruha game URL')
    fetch = fetch or Session().fetch
    source = catalog.decode_page(fetch(url, BASE))
    parsed = Article(source)
    if not parsed.title.strip():
        raise ValueError('Game title missing; browser verification may be required')
    entry = dict(previous or {})
    entry.pop("articleUrl", None)
    entry.update(id='igruha-' + re.search(r'/(\d+)-', url).group(1),
        title=parsed.title.strip(), sourcePageUrl=url, uploadDate=parsed.modified,
        coverUrl=parsed.cover, needsOnlineFix=False, uris=[], version='', installKind=0)
    # Restrict metadata to the article body, excluding recommendations and comments.
    body = source[source.find('<h1'):]
    body = re.split(r'<div[^>]+(?:id=["\'](?:dle-)?comments|class=["\']comment)', body, maxsplit=1, flags=re.I)[0]
    unquoted = urllib.parse.unquote(html.unescape(body))
    entry['steamAppId'] = next(iter(re.findall(r'(?:store\.steampowered\.com|steamdb\.info)/app/(\d+)', unquoted)), '')
    options = download_options(body)
    chosen = latest_download(options) if options else None
    size_text = chosen['size'] if chosen else parsed.size
    plain = html.unescape(re.sub(r'<[^>]+>', ' ', body))
    version = re.search(r'Версия игры\s*:\s*((?:Build\s+)?[\w.+-]+)', plain, re.I)
    if not version:
        version = re.search(r'\bv(\d+(?:\.\d+)*)', size_text, re.I)
    if chosen:
        entry['version'] = chosen['version']
    elif version:
        entry['version'] = version.group(1).strip()
    size = re.search(r'([\d.,]+\s*(?:GB|MB|ГБ|МБ))', size_text, re.I)
    if size:
        entry['sizeLabel'] = size.group(1)
    if re.search(r'RePack|репак', size_text, re.I):
        entry['installKind'] = 1
    if not parsed.downloads or (not options and re.search(r'class=["\']size-line["\']', body, re.I)):
        return entry
    # Keep one full distribution and its matching version/kind; never mix patch torrents.
    magnet, size = public_torrent(chosen['url'] if chosen else parsed.downloads[0], url, fetch)
    entry['uris'] = [magnet]
    entry['sizeLabel'] = f'{size / 1024**3:.2f} GB'
    return entry
