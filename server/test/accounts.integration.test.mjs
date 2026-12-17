import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import { createLocalJWKSet, exportJWK, generateKeyPair, SignJWT } from 'jose';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createOidcAuthenticator } from '../dist/oidc.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('account provisioning, profile ownership and visibility with PostgreSQL', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const { publicKey, privateKey } = await generateKeyPair('RS256');
  const issuer = 'https://auth.example.invalid/';
  const audience = 'corpagames-api';
  const authenticate = createOidcAuthenticator(issuer, audience, createLocalJWKSet({ keys: [await exportJWK(publicKey)] }));
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    accounts: { pool, authenticate },
  });
  context.after(async () => {
    await app.close();
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });
  await migrateDatabase(pool);

  const signToken = (subject, scope = 'profile', email = 'player@example.invalid') => new SignJWT({ scope, email })
    .setProtectedHeader({ alg: 'RS256' }).setSubject(subject).setIssuer(issuer).setAudience(audience)
    .setExpirationTime('5m').sign(privateKey);
  const owner = await signToken('owner');
  const visitor = await signToken('another-player');
  const uploadsOnly = await signToken('uploader', 'downloads:write');
  const request = (method, url, token, payload) => app.inject({
    method, url, payload, headers: token ? { authorization: `Bearer ${token}` } : {},
  });
  assert.equal((await request('PUT', '/v1/me')).statusCode, 401);
  assert.equal((await request('PUT', '/v1/me', uploadsOnly)).statusCode, 403);
  assert.equal((await request('GET', '/v1/me', owner)).statusCode, 404);

  const repeated = await Promise.all(Array.from({ length: 10 }, () => request('PUT', '/v1/me', owner)));
  for (const response of repeated) assert.equal(response.statusCode, 200);
  const profile = repeated[0].json();
  assert.match(profile.profileId, /^[0-9a-f-]{36}$/);
  assert.deepEqual(profile, { profileId: profile.profileId, displayName: null, visibility: 'private' });
  for (const response of repeated) assert.deepEqual(response.json(), profile);

  const changedEmail = await signToken('owner', 'profile', 'renamed@example.invalid');
  assert.deepEqual((await request('PUT', '/v1/me', changedEmail)).json(), profile);
  const visit = await request('PUT', '/v1/me', visitor);
  assert.equal(visit.statusCode, 200);
  assert.notEqual(visit.json().profileId, profile.profileId);
  const publicPath = `/v1/profiles/${profile.profileId}`;
  assert.equal((await request('GET', publicPath)).statusCode, 404);
  assert.equal((await request('GET', publicPath, owner)).statusCode, 200);
  assert.equal((await request('GET', publicPath, visitor)).statusCode, 404);

  const exposures = { displayName: '  Cafe\u0301  ', visibility: 'public' };
  const updated = await request('PATCH', '/v1/me/profile', owner, exposures);
  assert.equal(updated.statusCode, 200);
  assert.deepEqual(updated.json(), { profileId: profile.profileId, displayName: 'Café', visibility: 'public' });
  const publicResponse = await request('GET', publicPath);
  assert.equal(publicResponse.statusCode, 200);
  assert.equal(publicResponse.headers['cache-control'], 'no-store');
  assert.deepEqual(publicResponse.json(), { profileId: profile.profileId, displayName: 'Café', memberSince: publicResponse.json().memberSince });
  assert.ok(Number.isFinite(Date.parse(publicResponse.json().memberSince)));

  const attemptedOverride = await request('PATCH', '/v1/me/profile', visitor, { profileId: profile.profileId, displayName: 'Visitor' });
  assert.equal(attemptedOverride.statusCode, 200);
  assert.equal(attemptedOverride.json().profileId, visit.json().profileId);
  assert.equal((await request('GET', publicPath)).json().displayName, 'Café');
  for (const name of ['', ' \t ', 'Game\u0000player', '😀'.repeat(65)]) {
    assert.equal((await request('PATCH', '/v1/me/profile', owner, { displayName: name })).statusCode, 400);
  }
  assert.equal((await request('PATCH', '/v1/me/profile', owner, { visibility: 'everyone' })).statusCode, 400);
  const edits = await Promise.all([
    request('PATCH', '/v1/me/profile', owner, { displayName: 'New name' }),
    request('PATCH', '/v1/me/profile', owner, { visibility: 'friends' }),
  ]);
  for (const response of edits) assert.equal(response.statusCode, 200);
  assert.equal((await request('GET', publicPath, visitor)).statusCode, 404);
  const ownAfterEdit = await request('GET', '/v1/me', owner);
  assert.equal(ownAfterEdit.headers['cache-control'], 'no-store');
  assert.deepEqual(ownAfterEdit.json(), { profileId: profile.profileId, displayName: 'New name', visibility: 'friends' });
  assert.equal((await request('PATCH', '/v1/me/profile', owner, { displayName: null, visibility: 'private' })).json().displayName, null);
  assert.equal((await pool.query('SELECT count(*)::integer AS total FROM accounts')).rows[0].total, 2);
});
