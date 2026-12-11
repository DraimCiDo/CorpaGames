import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { mergeCatalogGames } from '../dist/catalog.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('public activity honors independent settings, device sessions, revocation and expiry', {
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

  const request = (method, url, payload, token) => app.inject({
    method, url, payload, headers: token ? { authorization: `Bearer ${token}` } : {},
  });
  const credentials = { email: 'activity@example.test', password: 'a-test-password' };
  const registration = await request('POST', '/v1/auth/register', credentials);
  assert.equal(registration.statusCode, 201);
  const { profile, accessToken: first } = registration.json();
  const login = await request('POST', '/v1/auth/login', credentials);
  assert.equal(login.statusCode, 200);
  const second = login.json().accessToken;
  const settings = '/v1/me/activity-visibility';
  const publicUrl = `/v1/profiles/${profile.profileId}`;
  const heartbeat = '/v1/me/launcher-presence';
  const publicProfile = async () => {
    const response = await request('GET', publicUrl);
    assert.equal(response.statusCode, 200);
    assert.equal(response.headers['cache-control'], 'no-store');
    return response.json();
  };

  assert.equal((await request('PUT', heartbeat, { gameId: null })).statusCode, 401);
  assert.equal((await request('PUT', settings, { sharePlayTime: true, shareLauncherActivity: true })).statusCode, 401);
  assert.deepEqual((await request('GET', settings, undefined, first)).json(), {
    sharePlayTime: false, shareLauncherActivity: false,
  });

  const previous = randomUUID();
  const current = randomUUID();
  await pool.query("INSERT INTO catalog_games (id, title) VALUES ($1,'Old game title'), ($2,'Game title')", [previous, current]);
  const interval = { sessionId: randomUUID(), ordinal: 0, gameId: previous, startedAtMs: Date.now() - 3_000, durationMs: 1_000 };
  assert.equal((await request('POST', '/v1/me/play-time', { intervals: [interval] }, first)).statusCode, 204);
  assert.equal((await request('PUT', heartbeat, { gameId: randomUUID() }, first)).statusCode, 422);
  assert.equal((await request('PUT', heartbeat, { gameId: previous }, first)).statusCode, 204);
  assert.equal((await request('PUT', heartbeat, { gameId: null }, second)).statusCode, 204);
  const initialProfile = await publicProfile();
  assert.deepEqual(initialProfile, { profileId: profile.profileId, displayName: null, memberSince: initialProfile.memberSince });

  assert.equal((await request('PUT', settings, { sharePlayTime: true, shareLauncherActivity: false }, first)).statusCode, 200);
  const hours = await publicProfile();
  assert.equal(hours.playTimeMilliseconds, 1_000);
  assert.ok(!('activity' in hours));

  const choice = { sharePlayTime: false, shareLauncherActivity: true };
  assert.deepEqual((await request('PUT', settings, choice, first)).json(), choice);
  await mergeCatalogGames(pool, previous, current);
  const playing = await publicProfile();
  assert.deepEqual(playing.activity, { online: true, game: { id: current, title: 'Game title' } });
  assert.ok(!('playTimeMilliseconds' in playing));

  assert.equal((await request('PUT', heartbeat, { gameId: null }, first)).statusCode, 204);
  assert.deepEqual((await publicProfile()).activity, { online: true, game: null });
  assert.equal((await request('PUT', heartbeat, { gameId: current }, first)).statusCode, 204);
  assert.equal((await request('DELETE', '/v1/auth/session', undefined, first)).statusCode, 204);
  assert.equal((await request('PUT', heartbeat, { gameId: current }, first)).statusCode, 401);
  assert.deepEqual((await publicProfile()).activity, { online: true, game: null });
  assert.equal((await pool.query('SELECT count(*)::int AS total FROM launcher_presence')).rows[0].total, 1);

  const hash = createHash('sha256').update(second).digest();
  await pool.query("UPDATE launcher_presence SET updated_at = now() - interval '91 seconds' WHERE session_hash = $1", [hash]);
  assert.deepEqual((await publicProfile()).activity, { online: false, game: null });
  assert.equal((await request('PUT', heartbeat, { gameId: current }, second)).statusCode, 204);
  await pool.query('UPDATE account_sessions SET expires_at = now() WHERE token_hash = $1', [hash]);
  assert.deepEqual((await publicProfile()).activity, { online: false, game: null });

  const third = (await request('POST', '/v1/auth/login', credentials)).json().accessToken;
  assert.equal((await request('PATCH', '/v1/me/profile', { visibility: 'private' }, third)).statusCode, 200);
  assert.equal((await request('GET', publicUrl)).statusCode, 404);
  assert.deepEqual((await request('GET', settings, undefined, third)).json(), choice);
});
