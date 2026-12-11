import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import { createLocalJWKSet, exportJWK, generateKeyPair, SignJWT } from 'jose';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { createDownloadAuthorizer } from '../dist/download-event-auth.js';
import { configuredOidcAuthenticator, createOidcAuthenticator } from '../dist/oidc.js';
import { migrateDatabase } from '../dist/database.js';
import { recordDownloadCompletions } from '../dist/download-events.js';

const appServices = {
  checkDatabase: async () => {},
  resolveGame: async () => null,
  resolveGameById: async () => null,
};
const endpoint = '/v1/download-completions';
const issuer = 'https://auth.example.invalid/';
const audience = 'corpagames-api';

function send(app, events, token) {
  return app.inject({
    method: 'POST', url: endpoint, payload: { events },
    headers: token ? { authorization: `Bearer ${token}` } : {},
  });
}

const event = { id: randomUUID(), occurredAt: '2026-01-02T03:04:05.000Z' };

test('enables download delivery only with a complete OIDC configuration', async (context) => {
  assert.equal(configuredOidcAuthenticator({}), undefined);
  assert.throws(() => configuredOidcAuthenticator({ DOWNLOADS_OIDC_ISSUER: issuer }), /requires/);
  assert.throws(() => configuredOidcAuthenticator({
    DOWNLOADS_OIDC_ISSUER: issuer, DOWNLOADS_OIDC_AUDIENCE: audience,
    DOWNLOADS_OIDC_JWKS_URL: 'http://example.invalid/keys',
  }), /HTTPS/);
  const app = await buildApp(appServices);
  context.after(() => app.close());
  assert.equal((await send(app, [event])).statusCode, 404);
});

test('requires a valid scoped token and a bounded event batch', async (context) => {
  const { publicKey, privateKey } = await generateKeyPair('RS256');
  const jwk = await exportJWK(publicKey);
  const authorize = createDownloadAuthorizer(createOidcAuthenticator(issuer, audience, createLocalJWKSet({ keys: [jwk] })));
  const records = [];
  const app = await buildApp({ ...appServices, downloads: { authorize, record: async (events) => { records.push(...events); } } });
  context.after(() => app.close());
  const token = (scope, tokenAudience = audience, expiration = '5m', tokenIssuer = issuer) =>
    new SignJWT({ scope }).setProtectedHeader({ alg: 'RS256' }).setSubject('test-account')
      .setIssuer(tokenIssuer).setAudience(tokenAudience).setExpirationTime(expiration).sign(privateKey);
  const valid = await token('profile downloads:write');
  const invalid = await Promise.all([
    token('downloads:write', 'another-api'),
    token('downloads:write', audience, 1),
    token('downloads:write', audience, '5m', 'https://other.example.invalid/'),
  ]);
  assert.equal((await send(app, [event])).statusCode, 401);
  for (const bearer of invalid) assert.equal((await send(app, [event], bearer)).statusCode, 401);
  assert.equal((await send(app, [event], await token('profile'))).statusCode, 403);
  assert.equal((await send(app, [], valid)).statusCode, 400);
  assert.equal((await send(app, Array(101).fill(event), valid)).statusCode, 400);
  assert.equal((await send(app, [{ ...event, occurredAt: 'invalid' }], valid)).statusCode, 400);
  assert.equal((await send(app, [{ ...event, id: 'invalid' }], valid)).statusCode, 400);
  assert.equal(records.length, 0);
  assert.equal((await send(app, [event], valid)).statusCode, 204);
  assert.deepEqual(records, [event]);
});

const connectionString = process.env.TEST_DATABASE_URL;

test('parallel batches and a lost acknowledgement count each download once in PostgreSQL', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  await admin.query(`CREATE SCHEMA ${schema}`);
  context.after(async () => {
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });
  await migrateDatabase(pool);
  const second = { id: randomUUID(), occurredAt: '2026-01-02T03:06:05.000Z' };
  const app = await buildApp({
    ...appServices,
    downloads: {
      authorize: async (header) => header === 'Bearer test-session' ? 'authorized' : 'unauthenticated',
      record: (events) => recordDownloadCompletions(pool, events),
    },
  });
  context.after(() => app.close());
  assert.equal((await send(app, [event])).statusCode, 401);
  const responses = await Promise.all(Array.from({ length: 10 }, (_, index) =>
    send(app, index % 2 === 0 ? [event, event, second] : [second, event], 'test-session')));
  for (const response of responses) assert.equal(response.statusCode, 204);
  const changedTime = { ...event, occurredAt: '2026-01-03T03:04:05.000Z' };
  assert.equal((await send(app, [changedTime], 'test-session')).statusCode, 204);
  const { rows } = await pool.query('SELECT id, occurred_at FROM download_completions ORDER BY occurred_at');
  assert.deepEqual(rows.map((row) => ({ id: row.id, occurredAt: row.occurred_at.toISOString() })), [event, second]);
});
