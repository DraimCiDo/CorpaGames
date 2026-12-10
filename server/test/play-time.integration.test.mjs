import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { mergeCatalogGames } from '../dist/catalog.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('play time is private, retries are idempotent and overlapping intervals count once', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    nativeAuthPool: pool, accounts: { pool, authenticate: createNativeAuthenticator(pool) },
  });
  context.after(async () => {
    await app.close();
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });
  await migrateDatabase(pool);
  const api = '/v1/me/play-time';
  const request = (method, url, payload, token) => app.inject({
    method, url, payload, headers: token ? { authorization: `Bearer ${token}` } : {},
  });
  async function register(email) {
    const response = await request('POST', '/v1/auth/register', { email, password: 'a-test-password' });
    assert.equal(response.statusCode, 201);
    return response.json();
  }

  const owner = await register('owner@example.test');
  const other = await register('other@example.test');
  assert.equal((await request('GET', api)).statusCode, 401);
  assert.deepEqual((await request('GET', api, undefined, owner.accessToken)).json(), {
    totalMilliseconds: 0, games: [],
  });

  const oldGame = randomUUID();
  const game = randomUUID();
  const secondGame = randomUUID();
  await pool.query("INSERT INTO catalog_games (id, title) VALUES ($1,'Old reference'), ($2,'First game'), ($3,'Second game')",
    [oldGame, game, secondGame]);

  const start = Date.now() - 3_600_000;
  const sessionId = randomUUID();
  const interval = (gameId, startedAtMs, durationMs) => ({ sessionId: randomUUID(), ordinal: 0, gameId, startedAtMs, durationMs });
  const events = [
    { ...interval(oldGame, start, 10_000), sessionId },
    { ...interval(oldGame, start + 10_000, 3_000), sessionId, ordinal: 1 },
    interval(game, start + 5_000, 12_000),
    interval(secondGame, start + 12_000, 10_000),
    interval(secondGame, start + 50_000, 2_000),
  ];
  assert.equal((await request('POST', api, { intervals: events })).statusCode, 401);
  const future = interval(game, Date.now() + 600_000, 1_000);
  assert.equal((await request('POST', api, { intervals: [future] }, owner.accessToken)).statusCode, 400);
  const unknown = interval(randomUUID(), start, 3_000);
  assert.equal((await request('POST', api, { intervals: [events[0], unknown] }, owner.accessToken)).statusCode, 422);
  assert.equal((await pool.query('SELECT count(*)::integer AS total FROM play_time_intervals')).rows[0].total, 0);

  const retries = await Promise.all(Array.from({ length: 10 }, (_, index) =>
    request('POST', api, { intervals: index % 2 ? events : [...events].reverse() }, owner.accessToken)));
  assert.ok(retries.every((response) => response.statusCode === 204));
  assert.equal((await pool.query('SELECT count(*)::integer AS total FROM play_time_intervals')).rows[0].total, 5);

  await mergeCatalogGames(pool, oldGame, game);
  const result = await request('GET', api, undefined, owner.accessToken);
  assert.equal(result.statusCode, 200);
  assert.equal(result.headers['cache-control'], 'no-store');
  assert.equal(result.json().totalMilliseconds, 24_000);
  assert.deepEqual(result.json().games.sort((a, b) => a.title.localeCompare(b.title)), [
    { gameId: game, title: 'First game', milliseconds: 17_000 },
    { gameId: secondGame, title: 'Second game', milliseconds: 12_000 },
  ]);
  assert.deepEqual((await request('GET', api, undefined, other.accessToken)).json(), {
    totalMilliseconds: 0, games: [],
  });
  assert.equal((await request('POST', api, { intervals: [events[0]] }, other.accessToken)).statusCode, 204);
  assert.equal((await request('GET', api, undefined, other.accessToken)).json().totalMilliseconds, 10_000);
  const publicProfile = await request('GET', `/v1/profiles/${owner.profile.profileId}`);
  assert.equal(publicProfile.statusCode, 200);
  assert.ok(!('totalMilliseconds' in publicProfile.json()));
  assert.equal(publicProfile.json().games, undefined);
  const visibility = (sharePlayTime) => request('PUT', '/v1/me/activity-visibility',
    { sharePlayTime, shareLauncherActivity: false }, owner.accessToken);
  assert.equal((await visibility(true)).statusCode, 200);
  const shared = (await request('GET', `/v1/profiles/${owner.profile.profileId}`)).json();
  assert.equal(shared.playTimeMilliseconds, 24_000);
  assert.deepEqual(shared.games.map(({ lastPlayedAtMs, ...game }) => game).sort((a, b) => a.title.localeCompare(b.title)), [
    { gameId: game, title: 'First game', milliseconds: 17_000 },
    { gameId: secondGame, title: 'Second game', milliseconds: 12_000 },
  ]);
  assert.ok(shared.games.every(({ lastPlayedAtMs }) => lastPlayedAtMs > start));
  assert.ok(shared.games[0].lastPlayedAtMs >= shared.games[1].lastPlayedAtMs);
  const recentIds = Array.from({ length: 21 }, () => randomUUID());
  await pool.query(`INSERT INTO catalog_games (id, title)
    SELECT value::uuid, 'Recent game' FROM jsonb_array_elements_text($1::jsonb)`, [JSON.stringify(recentIds)]);
  const recentEvents = recentIds.map((id, index) => interval(id, start + 60_000 + index * 1_000, 1_000));
  assert.equal((await request('POST', api, { intervals: recentEvents }, owner.accessToken)).statusCode, 204);
  const recentProfile = (await request('GET', `/v1/profiles/${owner.profile.profileId}`)).json();
  assert.equal(recentProfile.games.length, 20);
  assert.equal(recentProfile.games[0].gameId, recentIds[20]);
  assert.equal(recentProfile.games[19].gameId, recentIds[1]);
  assert.equal((await visibility(false)).statusCode, 200);
  assert.equal((await request('GET', `/v1/profiles/${owner.profile.profileId}`)).json().games, undefined);
});
