#!/usr/bin/env python3
"""Build an Arachnel catalog from public Online-Fix pages and torrent metadata."""
import argparse
import concurrent.futures
import hashlib
import html
from html.parser import HTMLParser
import json
from pathlib import Path
import re
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

BASE = 'https://online-fix.me/'
LIMIT = 4 * 1024 * 1024
_RATE_LOCK = threading.Lock()
_NEXT_REQUEST = {}

def wait_for_host(url):
    host = urllib.parse.urlsplit(url).hostname
    with _RATE_LOCK:
        delay = max(0, _NEXT_REQUEST.get(host, 0) - time.monotonic())
        _NEXT_REQUEST[host] = time.monotonic() + delay + 0.5
    if delay:
        time.sleep(delay)


def fetch(url, referer=BASE, limit=LIMIT):
    if urllib.parse.urlsplit(url).scheme != 'https':
        raise ValueError('HTTPS is required')
    request = urllib.request.Request(url, headers={
        'User-Agent': 'CorpaGames/0.1 (Arachnel source plugin)', 'Referer': referer})
    wait_for_host(url)
    try:
        with urllib.request.urlopen(request, timeout=15) as response:
            data = response.read(limit + 1)
    except urllib.error.HTTPError as error:
        if error.code == 429:
            try:
                seconds = min(300, max(30, int(error.headers.get('Retry-After', '60'))))
            except ValueError:
                seconds = 60
            with _RATE_LOCK:
                _NEXT_REQUEST[urllib.parse.urlsplit(url).hostname] = time.monotonic() + seconds
        raise
    if len(data) > limit:
        raise ValueError('Response exceeds metadata limit')
    return data


def decode_page(data):
    match = re.search(rb'charset=["\']?([a-zA-Z0-9_-]+)', data[:8192], re.I)
    if match:
        return data.decode(match.group(1).decode('ascii'), 'replace')
    try:
        return data.decode('utf-8')
    except UnicodeDecodeError:
        return data.decode('windows-1251')


class Links(HTMLParser):
    def __init__(self, source):
        super().__init__(convert_charrefs=True)
        self.links = []
        self.title = ''
        self.labels = {}
        self._href = None
        self._label = []
        self.in_title = False
        self.feed(source)

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if tag == 'a' and attrs.get('href'):
            self.links.append(attrs['href'])
            self._href = attrs['href']
            self._label = []
        if tag == 'h1' and attrs.get('id') == 'news-title':
            self.in_title = True

    def handle_endtag(self, tag):
        if tag == 'a' and self._href:
            label = ' '.join(self._label).strip()
            if len(label) > len(self.labels.get(self._href, '')):
                self.labels[self._href] = label
            self._href = None
        if tag == 'h1':
            self.in_title = False

    def handle_data(self, data):
        if self._href:
            self._label.append(data)
        if self.in_title:
            self.title += data


def decode_torrent(data):
    """Retain the original info slice: re-encoding can change the info hash."""
    info_span = None

    def parse(pos, depth=0):
        nonlocal info_span
        if depth > 64 or pos >= len(data):
            raise ValueError('Invalid bencode depth or length')
        token = data[pos:pos + 1]
        if token == b'i':
            end = data.index(b'e', pos)
            return int(data[pos + 1:end]), end + 1
        if token in (b'l', b'd'):
            dictionary = token == b'd'
            result = {} if dictionary else []
            pos += 1
            while pos < len(data) and data[pos:pos + 1] != b'e':
                value, pos = parse(pos, depth + 1)
                if dictionary:
                    if not isinstance(value, bytes) or value in result:
                        raise ValueError('Invalid dictionary key')
                    start = pos
                    item, pos = parse(pos, depth + 1)
                    result[value] = item
                    if depth == 0 and value == b'info':
                        info_span = (start, pos)
                else:
                    result.append(value)
            if pos >= len(data):
                raise ValueError('Unterminated bencode')
            return result, pos + 1
        colon = data.index(b':', pos)
        length = int(data[pos:colon])
        end = colon + 1 + length
        if length < 0 or end > len(data):
            raise ValueError('Invalid byte string length')
        return data[colon + 1:end], end

    root, end = parse(0)
    if end != len(data) or not isinstance(root, dict) or info_span is None:
        raise ValueError('Not a torrent')
    info = root[b'info']
    if not isinstance(info, dict) or not isinstance(info.get(b'pieces'), bytes):
        raise ValueError('A BitTorrent v1 info dictionary is required')
    digest = hashlib.sha1(data[info_span[0]:info_span[1]]).hexdigest()
    name = info.get(b'name.utf-8', info.get(b'name', b'game')).decode('utf-8', 'replace')
    trackers = []
    if isinstance(root.get(b'announce'), bytes):
        trackers.append(root[b'announce'])
    for tier in root.get(b'announce-list', []):
        if isinstance(tier, list):
            trackers.extend(x for x in tier if isinstance(x, bytes))
    params = [('xt', 'urn:btih:' + digest), ('dn', name)]
    for tracker in dict.fromkeys(trackers):
        params.append(('tr', tracker.decode('utf-8', 'replace')))
    size = info.get(b'length', 0)
    if b'files' in info:
        size = sum(f.get(b'length', 0) for f in info[b'files'])
    return 'magnet:?' + urllib.parse.urlencode(params), size


def article_urls(source, page_url=BASE):
    urls = []
    for link in Links(source).links:
        url = urllib.parse.urljoin(page_url, link).split('#')[0]
        parsed = urllib.parse.urlsplit(url)
        if parsed.hostname == 'online-fix.me' and re.search(r'/games/.*/\d+-[^/]+\.html$', parsed.path):
            urls.append(url)
    return list(dict.fromkeys(urls))


def read_article(url, previous=None):
    source = decode_page(fetch(url))
    page = Links(source)
    modified = re.search(r'itemprop=["\']dateModified["\'][^>]*>([^<]+)', source, re.I)
    published = re.search(r'itemprop=["\']datePublished["\'][^>]*>([^<]+)', source, re.I)
    stamp = (modified or published).group(1).strip() if modified or published else ''
    if previous and stamp and previous.get('uploadDate') == stamp:
        return previous
    if not page.title.strip():
        raise ValueError('Game title missing; the site may require browser verification')
    directories = []
    for link in page.links:
        target = urllib.parse.urljoin(url, link)
        parsed = urllib.parse.urlsplit(target)
        if parsed.scheme == 'https' and parsed.hostname == 'uploads.online-fix.me' and parsed.path.startswith('/torrents/'):
            directories.append(target)
    if not directories:
        raise ValueError('No public torrent link; browser sign-in or another delivery method is required')
    torrents = []
    for directory in dict.fromkeys(directories):
        if urllib.parse.urlsplit(directory).path.lower().endswith('.torrent'):
            torrents.append(directory)
            continue
        index = decode_page(fetch(directory, url))
        for link in Links(index).links:
            target = urllib.parse.urljoin(directory, link)
            parsed = urllib.parse.urlsplit(target)
            if parsed.hostname == 'uploads.online-fix.me' and parsed.path.lower().endswith('.torrent'):
                torrents.append(target)
    if not torrents:
        raise ValueError('No torrent files found in the public directory')
    magnets, sizes = [], []
    for torrent in sorted(set(torrents)):
        magnet, size = decode_torrent(fetch(torrent, url))
        magnets.append(magnet)
        sizes.append(size)
    text = html.unescape(re.sub(r'<[^>]+>', ' ', source))
    version = re.search(r'(?:Версия игры|Game version)\s*:\s*([^\s<]+)', text, re.I)
    number = re.search(r'/(\d+)-[^/]+\.html$', url).group(1)
    return {
        'id': 'online-fix-' + number,
        'title': re.sub(r'\s+(?:по сети|Online)$', '', page.title.strip(), flags=re.I),
        'sourcePageUrl': url, 'version': version.group(1) if version else '',
        'sizeLabel': f'{max(sizes) / 1024**3:.2f} GB',
        'uploadDate': stamp,
        'steamAppId': next(iter(re.findall(r'(?:store\.steampowered\.com/app/|store_trailers/)(\d+)', source)), ''),
        'needsOnlineFix': True, 'uris': magnets,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pages', type=int, default=1)
    parser.add_argument('--article', action='append', default=[])
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    if not 1 <= args.pages <= 100:
        parser.error('--pages must be between 1 and 100')
    urls = list(args.article)
    if not urls:
        for page in range(1, args.pages + 1):
            url = BASE if page == 1 else BASE + f'page/{page}/'
            urls.extend(article_urls(decode_page(fetch(url)), url))
    entries, failures = [], []
    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
        jobs = {executor.submit(read_article, url): url for url in dict.fromkeys(urls)}
        for job in concurrent.futures.as_completed(jobs):
            try:
                entries.append(job.result())
            except Exception as error:
                failures.append({'url': jobs[job], 'error': str(error)})
    for failure in failures:
        print(json.dumps(failure, ensure_ascii=False), file=sys.stderr)
    if not entries:
        raise SystemExit('No downloadable games found; previous catalog was preserved')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_suffix('.tmp')
    temporary.write_text(json.dumps({'entries': sorted(entries, key=lambda x: x['id'])}, ensure_ascii=False, indent=2), encoding='utf-8')
    temporary.replace(args.output)
    print(f'{len(entries)} games, {len(failures)} skipped', file=sys.stderr)


if __name__ == '__main__':
    main()
