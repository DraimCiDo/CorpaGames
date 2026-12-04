import assert from 'node:assert/strict';
import { test } from 'node:test';
import { parseStableRelease } from '../app/download/releases.ts';

const base = 'https://github.com/DraimCiDo/CorpaGames/releases/download/v1.2.3/';
const sha = 'a'.repeat(64);
const asset = (name, url = base + name) => ({ name, browser_download_url: url, digest: 'sha256:' + sha, size: 1024 });

test('stable installer links use official versioned release assets and expose a digest', () => {
  const input = {
    tag_name: 'v1.2.3', draft: false, prerelease: false,
    assets: [
      asset('CorpaGames-1.2.3-Setup.exe', 'https://elsewhere.example/Setup.exe'),
      asset('CorpaGames-1.2.3-x86_64.AppImage'), asset('checksums.sha256'),
      asset('CorpaGames-x86_64.AppImage'),
    ],
  };
  const release = parseStableRelease(input);
  assert.equal(release.version, '1.2.3');
  assert.equal(release.windows, null);
  assert.equal(release.linux.url, base + 'CorpaGames-1.2.3-x86_64.AppImage');
  assert.equal(release.linux.sha256, sha);
  assert.equal(release.checksums.url, base + 'checksums.sha256');
  const withWindows = parseStableRelease({ ...input, assets: [...input.assets, asset('CorpaGames-1.2.3-Setup.exe')] });
  assert.equal(withWindows.windows.url, base + 'CorpaGames-1.2.3-Setup.exe');
  assert.equal(withWindows.windows.sha256, sha);
  assert.equal(parseStableRelease({ ...input, prerelease: true }), null);
  assert.equal(parseStableRelease({ ...input, draft: true }), null);
  assert.equal(parseStableRelease({ ...input, tag_name: 'v1.2.3-preview' }), null);
});
