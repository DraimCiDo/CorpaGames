import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';
import { linkVerifiedWalletAccount, recordVerifiedUnlock, registerWalletAchievement } from '../dist/achievement-wallet.js';
const connectionString = process.env.TEST_DATABASE_URL;

test('provider disconnect reauthenticates, isolates bindings and preserves earned rewards across concurrent events', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async context => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const app = await buildApp({ checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    nativeAuthPool: pool, accounts: { pool, authenticate: createNativeAuthenticator(pool) } });
  context.after(async () => { await app.close(); await pool.end(); await admin.query(`DROP SCHEMA ${schema} CASCADE`); await admin.end(); });
  await migrateDatabase(pool);
  const password = 'a-test-password';
  const request = (method, url, user, payload) => app.inject({ method, url, payload,
    headers: user ? { authorization: 'Bearer ' + user.accessToken } : {} });
  const register = async name => {
    const response = await request('POST', '/v1/auth/register', null, { email: `${name}@example.test`, password });
    assert.equal(response.statusCode, 201); return response.json();
  };
  const owner = await register('owner');
  const peer = await register('peer');
  const profileId = owner.profile.profileId;
  const gameId = randomUUID();
  await pool.query("INSERT INTO catalog_games(id,title) VALUES ($1,'Provider fixture')", [gameId]);
  for (const id of ['one','two','three']) await registerWalletAchievement(pool, {
    id: randomUUID(), gameId, title: id, references: [{ provider: 'fixture', externalGameId: 'game', externalAchievementId: id }],
  });
  assert.ok(await linkVerifiedWalletAccount(pool, profileId, 'fixture', 'own-subject'));
  assert.ok(await linkVerifiedWalletAccount(pool, profileId, 'fixture-alt', 'own-alt'));
  assert.ok(await linkVerifiedWalletAccount(pool, peer.profile.profileId, 'fixture', 'peer-subject'));
  await pool.query("UPDATE wallet_verified_accounts SET linked_at = clock_timestamp() - interval '1 minute'");
  await pool.query("INSERT INTO local_achievement_progress VALUES ($1,10,ARRAY['local'])", [profileId]);
  const unlock = (id, subject = 'own-subject') => recordVerifiedUnlock(pool, {
    provider: 'fixture', subject, externalGameId: 'game', externalAchievementId: id,
    evidenceId: randomUUID(), unlockedAt: new Date().toISOString(), rarityPercent: 0.5,
  });
  assert.equal((await unlock('one')).status, 'awarded');
  const before = (await request('GET', '/v1/me/wallet', owner)).json().balance;
  const path = '/v1/me/providers';
  const target = path + '/fixture';
  const draft = { profileId, password, subject: 'own-subject' };
  assert.equal((await request('GET', path)).statusCode, 401);
  const listed = await request('GET', path, owner);
  assert.equal(listed.headers['cache-control'], 'no-store');
  assert.deepEqual(listed.json().providers.map(({ provider, subject }) => [provider, subject]),
    [['fixture','own-subject'], ['fixture-alt','own-alt']]);
  assert.ok(!listed.body.includes(peer.accessToken) && !listed.body.includes('peer-subject'));
  assert.equal((await request('DELETE', target, null, draft)).statusCode, 401);
  assert.equal((await request('DELETE', target, owner, { ...draft, password: 'a-wrong-password' })).statusCode, 403);
  assert.equal((await request('DELETE', target, peer, draft)).statusCode, 409);
  assert.equal((await request('DELETE', target, owner, { ...draft, subject: 'peer-subject' })).statusCode, 204);
  assert.deepEqual((await request('GET', path, peer)).json().providers.map(({ subject }) => subject), ['peer-subject']);
  const concurrent = await Promise.all([request('DELETE', target, owner, draft), unlock('two')]);
  assert.equal(concurrent[0].statusCode, 204);
  assert.ok(['awarded','ineligible'].includes(concurrent[1].status));
  assert.equal((await request('DELETE', target, owner, draft)).statusCode, 204);
  assert.deepEqual((await request('GET', path, owner)).json().providers.map(({ provider }) => provider), ['fixture-alt']);
  const after = (await request('GET', '/v1/me/wallet', owner)).json().balance;
  assert.ok(BigInt(after) >= BigInt(before));
  assert.equal((await unlock('three')).status, 'ineligible');
  assert.equal((await request('GET', '/v1/me/wallet', owner)).json().balance, after);
  assert.equal((await unlock('one', 'peer-subject')).status, 'awarded');
  assert.deepEqual((await pool.query('SELECT unlocked_ids FROM local_achievement_progress WHERE profile_id = $1', [profileId])).rows,
    [{ unlocked_ids: ['local'] }]);
  assert.equal((await request('GET', '/v1/me', owner)).statusCode, 200);
});
