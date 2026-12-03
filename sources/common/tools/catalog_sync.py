#!/usr/bin/env python3
"""Incremental full-source catalog sync. The previous snapshot remains usable during refresh."""
import argparse
import concurrent.futures
from datetime import datetime, timezone
import hashlib
import html
import json
import os
from pathlib import Path
import re
import sys
import time
import urllib.parse
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE if (HERE / 'catalog.py').exists() else HERE.parents[1] / 'onlinefix' / 'tools'))
import catalog
import igruha

FREETP_FEED = 'https://gitlab.com/BadKiko/freetp-hydra-link/-/raw/main/games-arachnel.json?ref_type=heads'
ONLINEFIX_FEED = 'https://raw.githubusercontent.com/ArnamentGames/HydraLinks/main/onlinefix.json'
TTL = 6 * 3600


def atomic_json(path, value):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + '.tmp')
    temporary.write_text(json.dumps(value, ensure_ascii=False, separators=(',', ':')), encoding='utf-8')
    temporary.replace(path)


def read_json(path, default):
    try:
        return json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return default


def page(url):
    return catalog.decode_page(catalog.fetch(url))


def article_id(url, source):
    number = re.search(r'/(\d+)-[^/]+\.html$', urllib.parse.urlsplit(url).path)
    return source + '-' + number.group(1) if number else ''


def version_key(value):
    value = value.lstrip('vV')
    if not re.fullmatch(r'\d+(?:\.\d+)+', value):
        return ()
    result = [int(x) for x in value.split('.')]
    while result and result[-1] == 0:
        result.pop()
    return tuple(result)


def verified_payload(row):
    result = dict(row)
    expected = version_key(row.get('version', ''))
    uris = []
    for uri in row.get('uris', []):
        name = urllib.parse.parse_qs(urllib.parse.urlsplit(uri).query).get('dn', [''])[0]
        version = re.search(r'\bv(\d+(?:\.\d+)+)', name, re.I)
        if version and expected and version_key(version.group(1)) != expected:
            continue
        uris.append(uri)
    result['uris'] = uris
    return result


def normalize_seed(row):
    row = dict(row)
    row.setdefault('id', 'freetp-' + re.sub(r'[^a-z0-9а-яё]+', '-', row['title'].lower()).strip('-'))
    row['sourcePageUrl'] = row.get('sourcePageUrl') or row.get('articleUrl', '')
    row['sizeLabel'] = row.get('sizeLabel') or row.get('fileSize', '')
    if not row.get('version'):
        names = [urllib.parse.parse_qs(urllib.parse.urlsplit(u).query).get('dn', [''])[0] for u in row.get('uris', [])]
        version = re.search(r'\bv(\d+(?:\.\d+)+)', ' '.join(names), re.I)
        row['version'] = version.group(1) if version else ''
    return row


def discover_onlinefix(fetch_page=page):
    first = fetch_page(catalog.BASE)
    links = catalog.Links(first).links
    page_numbers = [int(n) for link in links for n in re.findall(r'/page/(\d+)/', link)]
    last = max(page_numbers, default=1)
    if last > 2000:
        raise ValueError('Unexpected pagination size')
    def collect(source, base):
        parsed = catalog.Links(source)
        result = {}
        for link, label in parsed.labels.items():
            target = urllib.parse.urljoin(base, link).split('#')[0]
            if target not in catalog.article_urls(source, base) or not label or label.isdigit():
                continue
            title = re.sub(r'\s+(?:по сети|Online)$', '', label, flags=re.I).strip()
            if len(title) > len(result.get(target, {}).get('title', '')):
                result[target] = {'title': title, 'modified': ''}
        return result
    urls = collect(first, catalog.BASE)
    def index(number):
        url = catalog.BASE + f'page/{number}/'
        return collect(fetch_page(url), url)
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as executor:
        for articles in executor.map(index, range(2, last + 1)):
            for url, meta in articles.items():
                if url not in urls or len(meta['title']) > len(urls[url]['title']):
                    urls[url] = meta
    if not urls:
        raise ValueError('The Online-Fix index did not contain game pages')
    return urls


def discover_freetp(fetch=catalog.fetch):
    ns = {'s': 'http://www.sitemaps.org/schemas/sitemap/0.9'}
    root = ET.fromstring(fetch('https://freetp.org/sitemap.xml'))
    sites = [n.text for n in root.findall('s:sitemap/s:loc', ns)
             if urllib.parse.urlsplit(n.text).hostname == 'freetp.org' and 'news' in n.text]
    result = {}
    for url in sites:
        for node in ET.fromstring(fetch(url)).findall('s:url', ns):
            link = node.findtext('s:loc', '', ns)
            if urllib.parse.urlsplit(link).hostname == 'freetp.org' and re.search(r'/po-seti/\d+-[^/]+\.html$', link):
                result[link] = node.findtext('s:lastmod', '', ns)
    if not result:
        raise ValueError('The FreeTP sitemap did not contain game pages')
    return result


def freetp_article(url, previous=None, modified=''):
    source = page(url)
    heading = re.search(r'<h[12][^>]*>(.*?)</h[12]>', source, re.I | re.S)
    title = html.unescape(re.sub('<[^>]+>', '', heading.group(1))).strip() if heading else ''
    title = re.sub(r'\s+(?:играть по сети|по сети|скачать игру).*$', '', title, flags=re.I).strip()
    if previous:
        title = previous['title']
    if not title:
        raise ValueError('Game title missing')
    entry = dict(previous or {})
    entry.update(id=entry.get('id') or article_id(url, 'freetp'), title=title, sourcePageUrl=url,
                 steamAppId=next(iter(re.findall(r'store\.steampowered\.com/app/(\d+)', source)), entry.get('steamAppId', '')))
    if modified:
        entry['uploadDate'] = modified
    torrent_names = re.findall(r'>\s*([^<>]*\.torrent)\s*</a>', source, re.I)
    version = re.search(r'\bv(\d+(?:\.\d+)+)', html.unescape(' '.join(torrent_names)), re.I)
    if version:
        current_version = version.group(1)
        old_version = entry.get('version', '')
        if old_version and version_key(old_version) != version_key(current_version):
            entry['uris'] = []
        if not entry.get('uris') or old_version:
            entry['version'] = current_version
    size = re.search(r'\[\s*([\d.,]+\s*(?:G[bi]|M[bi]|GB|MB|Г[бБ]|М[бБ])[^\]]*)\]', source, re.I)
    if size:
        entry['sizeLabel'] = re.sub(r'<[^>]+>', '', size.group(1)).replace(',', '.')
    # Existing public feed magnets remain usable; gated download pages are never treated as magnets.
    uris = [u for u in entry.get('uris', []) if u.startswith('magnet:')]
    uris.extend(html.unescape(u) for u in catalog.Links(source).links if u.startswith('magnet:'))
    entry['uris'] = list(dict.fromkeys(uris))
    entry.setdefault('installKind', 2 if 'Встроен Онлайн фикс' in source else 0)
    return entry


def snapshot(entries, status):
    rows = sorted((verified_payload(row) for row in entries.values()), key=lambda row: row['id'])
    return {'entries': rows, 'sync': dict(status, entries=len(rows), downloadable=sum(bool(x.get('uris')) for x in rows))}


def sync(source, output, force=False, max_items=None):
    state_path = output.with_suffix('.state.json')
    status_path = output.with_suffix('.status.json')
    state = read_json(state_path, {'articles': {}, 'entries': {}})
    if not state_path.exists():
        bundled = read_json(output, {}).get('sync', {})
        if bundled.get('phase') == 'complete' and bundled.get('completedAt'):
            try:
                state['lastComplete'] = datetime.fromisoformat(bundled['completedAt']).timestamp()
            except ValueError:
                pass
    if not force and not max_items and time.time() - state.get('lastComplete', 0) < TTL:
        return
    entries = state['entries']
    if not entries:
        for row in read_json(output, {}).get('entries', []):
            entries[row['sourcePageUrl']] = row
    errors = []
    status = {'source': source, 'phase': 'discovering', 'checked': 0, 'discovered': 0,
              'startedAt': datetime.now(timezone.utc).isoformat()}

    def save():
        atomic_json(output, snapshot(entries, status))
        atomic_json(state_path, state)
        atomic_json(status_path, dict(status, entries=len(entries), errors=errors[-50:]))

    atomic_json(status_path, status)
    if source == 'freetp':
        try:
            feed = json.loads(catalog.fetch(FREETP_FEED, limit=64 * 1024 * 1024))
            for row in feed.get('downloads', []):
                row = normalize_seed(row)
                url = row['sourcePageUrl']
                if url and url not in entries:
                    entries[url] = row
                elif url:
                    # Enrich from the live article, but refresh download links from the maintained feed.
                    current = entries[url]
                    incoming_version, current_version = row.get('version', ''), current.get('version', '')
                    if not current_version or version_key(incoming_version) == version_key(current_version):
                        current['uris'] = row.get('uris', [])
                        if incoming_version:
                            current['version'] = incoming_version
                        current['addons'] = row.get('addons', current.get('addons', []))
        except Exception as error:
            errors.append({'stage': 'feed', 'error': str(error)})
        save()
        urls = discover_freetp()
    elif source == 'igruha':
        discovered = igruha.discover()
        for url, row in discovered.items():
            entries[url] = row
        state['entries'] = {url: entries[url] for url in discovered}
        entries = state['entries']
        state['lastComplete'] = time.time()
        status.update(phase='complete', discovered=len(discovered), checked=len(discovered),
                      completedAt=datetime.now(timezone.utc).isoformat())
        save()
        print(json.dumps(dict(status, entries=len(entries))), flush=True)
        return
    else:
        urls = discover_onlinefix()
    if source == 'online-fix':
        by_title = {}
        def identity(title):
            title = title.lower().replace('&', ' and ')
            return re.sub(r'[^a-z0-9а-яё]+', '', title)
        for url, meta in urls.items():
            by_title.setdefault(identity(meta['title']), []).append(url)
            entries.setdefault(url, {'id': article_id(url, source), 'title': meta['title'],
                'sourcePageUrl': url, 'version': '', 'uploadDate': '', 'needsOnlineFix': True, 'uris': []})
        try:
            feed = json.loads(catalog.fetch(ONLINEFIX_FEED, limit=64 * 1024 * 1024))
            for raw in feed.get('downloads', []):
                title = raw['title']
                version = re.search(r'\s+(?:v)?(\d+(?:\.\d+)+)(?:\s.*)?$', title, re.I)
                if version:
                    title = title[:version.start()]
                matches = by_title.get(identity(title), [])
                if len(matches) != 1:
                    continue
                entry = entries[matches[0]]
                if not entry.get('uris') and raw.get('uris'):
                    entry.update(uris=raw['uris'], version=version.group(1) if version else '',
                                 uploadDate=raw.get('uploadDate', ''), sizeLabel=raw.get('fileSize', ''))
        except Exception as error:
            errors.append({'stage': 'feed', 'error': str(error)})
    status.update(phase='indexing', discovered=len(urls))
    pending = []
    for url, modified in urls.items():
        if isinstance(modified, dict):
            modified = modified.get('modified', '')
        record = state['articles'].get(url, {})
        if source == 'freetp' and record.get('ok') and modified and record.get('modified') == modified:
            continue
        if not force and time.time() - record.get('checkedAt', 0) < TTL:
            continue
        pending.append((url, modified))
    pending.sort(key=lambda pair: int(re.search(r'/(\d+)-', pair[0]).group(1)), reverse=True)
    if max_items:
        pending = pending[:max_items]
    status['pending'] = len(pending)
    save()

    def update(pair):
        url, modified = pair
        previous = entries.get(url)
        try:
            row = (freetp_article(url, previous, modified) if source == 'freetp'
                   else catalog.read_article(url, previous))
            return url, modified, row, ''
        except Exception as error:
            return url, modified, None, str(error)

    with concurrent.futures.ThreadPoolExecutor(max_workers=4) as executor:
        for url, modified, row, error in executor.map(update, pending):
            status['checked'] += 1
            state['articles'][url] = {'modified': modified, 'checkedAt': time.time(), 'ok': row is not None}
            if row:
                entries[url] = row
            else:
                errors.append({'url': url, 'error': error})
            if status['checked'] % 20 == 0:
                save()
                print(json.dumps(dict(status, entries=len(entries), errors=len(errors))), flush=True)
    if not max_items:
        # Only prune after discovery and all jobs succeeded; temporary network/auth failures retain entries.
        if not errors:
            state['entries'] = {u: e for u, e in entries.items() if u in urls}
            entries = state['entries']
        state['lastComplete'] = time.time()
    status.update(phase='partial' if max_items else 'complete', failed=len(errors), completedAt=datetime.now(timezone.utc).isoformat())
    save()
    print(json.dumps(dict(status, entries=len(entries), downloadable=sum(bool(x.get('uris')) for x in entries.values()))), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', choices=['freetp', 'online-fix', 'igruha'], required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--force', action='store_true')
    parser.add_argument('--article')
    parser.add_argument('--previous', type=Path)
    parser.add_argument('--max-items', type=int, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.article is not None:
        if not args.article.strip():
            parser.error("--article requires a non-empty game URL")
        previous = read_json(args.previous, {}).get('entries', [{}])[0] if args.previous else None
        row = (igruha.read_article(args.article, previous) if args.source == 'igruha'
               else catalog.read_article(args.article) if args.source == 'online-fix'
               else freetp_article(args.article, previous))
        atomic_json(args.output, {'entries': [row]})
        return
    args.output.parent.mkdir(parents=True, exist_ok=True)
    lock_path = args.output.with_suffix('.lock')
    with lock_path.open('a+') as lock:
        if os.name == 'posix':
            import fcntl
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                return
        else:
            import msvcrt
            lock.seek(0); lock.write('0'); lock.flush(); lock.seek(0)
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError:
                return
        try:
            sync(args.source, args.output, args.force, args.max_items)
        except Exception as error:
            atomic_json(args.output.with_suffix('.status.json'), {'source': args.source, 'phase': 'error', 'error': str(error)})
            raise


if __name__ == '__main__':
    main()
