import assert from 'node:assert/strict';
import { test } from 'node:test';
import { buildApp } from '../dist/app.js';
import { createSteamAchievementCatalog } from '../dist/steam-achievements.js';
import { createSteamRarityLookup } from '../dist/steam-rarity.js';

const payload = {
  game: { gameName: 'Fixture', availableGameStats: { achievements: [
    { name: 'FIRST', displayName: 'First', description: 'Finish the tutorial', hidden: 0 },
    { name: 'SECRET', displayName: 'Spoiler', description: 'Spoiler details', hidden: 1 },
  ] } },
};

test('public Steam rarity works without a key and computes bounded points from its percentage', async (context) => {
  let requests = 0;
  const steamRarity = createSteamRarityLookup(async (url) => {
    requests++;
    assert.equal(url.searchParams.get('gameid'), '440');
    assert.equal(url.searchParams.has('key'), false);
    return Response.json({ achievementpercentages: { achievements: [
      { name: 'FIRST', percent: '2.5' }, { name: 'COMMON', percent: 99 },
      { name: 'INVALID', percent: '101' },
    ] } });
  }, () => Date.parse('2026-01-01T00:00:00Z'));
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    steamAchievements: createSteamAchievementCatalog({ key: '', appIds: new Set() }), steamRarity,
  });
  context.after(() => app.close());
  const first = await app.inject('/v1/achievements/steam/440');
  assert.equal(first.statusCode, 200);
  assert.deepEqual(first.json(), {
    status: 'not_supported', rarityUpdatedAt: '2026-01-01T00:00:00.000Z',
    rarity: { FIRST: { percent: 2.5, points: 10 }, COMMON: { percent: 99, points: 1 } },
  });
  await app.inject('/v1/achievements/steam/440?lang=russian');
  assert.equal(requests, 1);
});

test('Steam catalog pairs concurrent requests and separates locales without returning hidden text', async (context) => {
  let requests = 0;
  const steamAchievements = createSteamAchievementCatalog({
    key: 'test-key', appIds: new Set(['440']),
    request: async (url, options) => {
      requests++;
      assert.equal(url.origin, 'https://api.steampowered.com');
      assert.equal(url.pathname, '/ISteamUserStats/GetSchemaForGame/v2/');
      assert.equal(url.searchParams.get('appid'), '440');
      assert.equal(url.searchParams.get('key'), 'test-key');
      assert.equal(options.redirect, 'error');
      await new Promise(resolve => setImmediate(resolve));
      const localized = structuredClone(payload);
      if (url.searchParams.get('l') === 'russian') localized.game.availableGameStats.achievements[0].displayName = 'Первый';
      return Response.json(localized);
    },
  });
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null, steamAchievements,
  });
  context.after(() => app.close());

  const [first, second] = await Promise.all([
    app.inject('/v1/achievements/steam/440'), app.inject('/v1/achievements/steam/440?lang=english'),
  ]);
  assert.equal(first.statusCode, 200);
  assert.equal(first.headers['cache-control'], 'private, max-age=0');
  assert.equal(first.body.includes('test-key'), false);
  assert.deepEqual(first.json(), second.json());
  assert.equal(requests, 1);
  assert.deepEqual(first.json().achievements, [
    { id: 'FIRST', name: 'First', description: 'Finish the tutorial', hidden: false },
    { id: 'SECRET', name: '', description: '', hidden: true },
  ]);
  const russian = await app.inject('/v1/achievements/steam/440?lang=russian');
  assert.equal(russian.json().achievements[0].name, 'Первый');
  assert.deepEqual((await app.inject('/v1/achievements/steam/730')).json(), { status: 'not_supported' });
  assert.equal((await app.inject('/v1/achievements/steam/440?lang=unexpected')).statusCode, 400);
  assert.equal(requests, 2);
});

test('Steam catalog uses stale results during rate limits and expires them', async () => {
  let now = Date.parse('2026-01-01T00:00:00Z');
  let requests = 0;
  const catalog = createSteamAchievementCatalog({
    key: 'test-key', appIds: new Set(['440', '730']), clock: () => now,
    request: async () => {
      if (++requests === 1) return Response.json(payload);
      return new Response(null, { status: 429, headers: { 'retry-after': '120' } });
    },
  });
  const live = await catalog('440');
  assert.equal(live.status, 'available');
  now += 7 * 60 * 60 * 1000;
  assert.deepEqual(await catalog('440'), { ...live, status: 'stale' });
  assert.equal((await catalog('730')).status, 'unavailable');
  assert.deepEqual(await catalog('440'), { ...live, status: 'stale' });
  assert.equal(requests, 2);
  now += 8 * 24 * 60 * 60 * 1000;
  assert.deepEqual(await catalog('440'), { status: 'unavailable' });
  assert.equal(requests, 3);
});

test('Steam metadata distinguishes absent credentials, malformed data and a game without achievements', async () => {
  const appIds = new Set(['440']);
  const disabled = createSteamAchievementCatalog({ key: '', appIds, request: async () => assert.fail() });
  assert.equal((await disabled('440')).status, 'unavailable');
  const invalid = createSteamAchievementCatalog({
    key: 'test-key', appIds, request: async () => Response.json({ game: {} }),
  });
  assert.equal((await invalid('440')).status, 'unavailable');
  const empty = createSteamAchievementCatalog({
    key: 'test-key', appIds, request: async () => Response.json({ game: { gameName: 'Fixture' } }),
  });
  assert.deepEqual((await empty('440')).achievements, []);
});
