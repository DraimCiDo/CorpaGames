import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createDownloadAuthorizer } from '../dist/download-event-auth.js';
import { recordDownloadCompletions } from '../dist/download-events.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('native registration creates a public profile, login reuses it and logout revokes the token', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const authenticate = createNativeAuthenticator(pool);
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    nativeAuthPool: pool, accounts: { pool, authenticate },
    downloads: { authorize: createDownloadAuthorizer(authenticate), record: (batch) => recordDownloadCompletions(pool, batch) },
  });
  context.after(async () => {
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });
  await migrateDatabase(pool);
  const request = (method, url, payload, token) => app.inject({
    method, url, payload, headers: token ? { authorization: `Bearer ${token}` } : {},
  });
  const credentials = { email: 'Player@example.test', password: 'a-test-password' };
  const registration = await request('POST', '/v1/auth/register', { ...credentials, displayName: 'Player' });
  assert.equal(registration.statusCode, 201);
  assert.equal(registration.headers['cache-control'], 'no-store');
  const { accessToken, profile } = registration.json();
  assert.match(accessToken, /^cg_[A-Za-z0-9_-]{43}$/);
  assert.equal(profile.visibility, 'public');
  assert.deepEqual((await request('GET', '/v1/auth/email', undefined, accessToken)).json(),
    { emailVerified: false, deliveryConfigured: false });
  assert.equal((await request('POST', '/v1/auth/email/request', {}, accessToken)).statusCode, 503);
  for (const email of [credentials.email, 'unknown@example.test'])
    assert.equal((await request('POST', '/v1/auth/password-reset/request', { email })).statusCode, 503);
  const publicUrl = `/v1/profiles/${profile.profileId}`;
  const publicProfile = (await request('GET', publicUrl)).json();
  assert.deepEqual(publicProfile, { profileId: profile.profileId, displayName: 'Player', memberSince: publicProfile.memberSince });
  assert.match(registration.body, /"expiresIn":/);
  assert.ok(!registration.body.includes(credentials.email));
  assert.ok(!registration.body.includes(credentials.password));
  const stored = await pool.query(`SELECT email, octet_length(password_salt) AS salt_bytes,
    octet_length(password_hash) AS hash_bytes FROM account_credentials`);
  assert.deepEqual(stored.rows, [{ email: 'player@example.test', salt_bytes: 16, hash_bytes: 32 }]);
  const storedSession = (await pool.query('SELECT token_hash FROM account_sessions')).rows[0];
  assert.equal(storedSession.token_hash.length, 32);
  assert.notEqual(storedSession.token_hash.toString(), accessToken);
  assert.equal((await request('POST', '/v1/auth/register', { ...credentials, email: 'player@example.test' })).statusCode, 409);
  assert.equal((await pool.query('SELECT count(*)::integer AS total FROM accounts')).rows[0].total, 1);
  const wrong = await request('POST', '/v1/auth/login', { ...credentials, password: 'different-password' });
  const missing = await request('POST', '/v1/auth/login', { ...credentials, email: 'missing@example.test' });
  assert.equal(wrong.statusCode, 401);
  assert.equal(wrong.body, missing.body);
  const login = await request('POST', '/v1/auth/login', { ...credentials, email: 'PLAYER@example.test' });
  assert.equal(login.statusCode, 200);
  const second = login.json();
  assert.deepEqual(second.profile, profile);
  assert.notEqual(second.accessToken, accessToken);
  assert.equal((await request('DELETE', '/v1/auth/session', undefined, accessToken)).statusCode, 204);
  assert.equal((await request('GET', '/v1/me', undefined, accessToken)).statusCode, 401);
  assert.equal((await request('GET', '/v1/me', undefined, second.accessToken)).statusCode, 200);
  const event = { id: randomUUID(), occurredAt: '2026-01-02T03:04:05.000Z' };
  assert.equal((await request('POST', '/v1/download-completions', { events: [event] }, second.accessToken)).statusCode, 204);
  assert.equal((await request('PATCH', '/v1/me/profile', { visibility: 'private' }, second.accessToken)).statusCode, 200);
  assert.equal((await request('GET', publicUrl)).statusCode, 404);
  await pool.query('UPDATE account_sessions SET expires_at = now()');
  assert.equal((await request('GET', '/v1/me', undefined, second.accessToken)).statusCode, 401);
});

test('devices expose only their own sessions and can revoke one or all other devices', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const authenticate = createNativeAuthenticator(pool);
  const app = await buildApp({ checkDatabase: async () => {}, resolveGame: async () => null,
    resolveGameById: async () => null, nativeAuthPool: pool, accounts: { pool, authenticate } });
  context.after(async () => {
    await app.close(); await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`); await admin.end();
  });
  await migrateDatabase(pool);
  const request = (method, url, token, payload) => app.inject({ method, url, payload,
    headers: token ? { authorization: `Bearer ${token}` } : {} });
  const credentials = { email: 'devices@example.test', password: 'a-test-password' };
  const first = (await request('POST', '/v1/auth/register', null, { ...credentials, deviceName: 'Linux desktop' })).json();
  const second = (await request('POST', '/v1/auth/login', null, { ...credentials, deviceName: 'Steam Deck' })).json();
  const outsider = (await request('POST', '/v1/auth/register', null,
    { ...credentials, email: 'another@example.test', deviceName: 'Windows' })).json();
  const path = '/v1/auth/sessions';
  assert.equal((await request('GET', path)).statusCode, 401);
  const listed = await request('GET', path, first.accessToken);
  assert.equal(listed.statusCode, 200);
  assert.equal(listed.headers['cache-control'], 'no-store');
  assert.equal(listed.json().sessions.length, 2);
  const current = listed.json().sessions.find(session => session.current);
  const peer = listed.json().sessions.find(session => !session.current);
  assert.equal(current.deviceName, 'Linux desktop');
  assert.equal(peer.deviceName, 'Steam Deck');
  assert.ok(current.createdAt && current.lastUsedAt && current.expiresAt);
  assert.ok(!listed.body.includes(first.accessToken) && !listed.body.includes(second.accessToken));
  assert.ok(!listed.body.includes('token_hash') && !listed.body.includes(credentials.email));
  assert.equal((await request('DELETE', `${path}/${current.id}`, outsider.accessToken)).statusCode, 204);
  assert.ok(await authenticate(`Bearer ${first.accessToken}`));
  assert.equal((await request('DELETE', `${path}/${peer.id}`, first.accessToken)).statusCode, 204);
  assert.equal(await authenticate(`Bearer ${second.accessToken}`), null);
  assert.equal((await request('DELETE', `${path}/${peer.id}`, first.accessToken)).statusCode, 204);
  const third = (await request('POST', '/v1/auth/login', null, credentials)).json();
  const fourth = (await request('POST', '/v1/auth/login', null, credentials)).json();
  assert.equal((await request('DELETE', path, first.accessToken)).statusCode, 204);
  assert.equal(await authenticate(`Bearer ${third.accessToken}`), null);
  assert.equal(await authenticate(`Bearer ${fourth.accessToken}`), null);
  assert.ok(await authenticate(`Bearer ${first.accessToken}`));
  assert.ok(await authenticate(`Bearer ${outsider.accessToken}`));
  assert.equal((await request('GET', path, first.accessToken)).json().sessions.length, 1);
  await pool.query("UPDATE account_sessions SET last_used_at = clock_timestamp() - interval '1 hour'");
  await authenticate(`Bearer ${first.accessToken}`);
  const refreshed = (await request('GET', path, first.accessToken)).json().sessions[0];
  assert.ok(Date.parse(refreshed.lastUsedAt) > Date.now() - 10_000);
  assert.equal((await request('DELETE', `${path}/${current.id}`, first.accessToken)).statusCode, 204);
  assert.equal((await request('GET', path, first.accessToken)).statusCode, 401);
  assert.equal((await request('DELETE', path, first.accessToken)).statusCode, 401);
  const badName = await request('POST', '/v1/auth/login', null, { ...credentials, deviceName: 'bad\u0000name' });
  assert.equal(badName.statusCode, 400);
});
