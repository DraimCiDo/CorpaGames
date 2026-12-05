import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { listProfileReports, readProfileReport, resolveProfileReport } from '../dist/profile-reports.js';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('legacy transfers require reciprocal confirmation and profile reports enter moderation', {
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
  const base = '/v1/me/friends';
  const register = async (displayName) => {
    const response = await request('POST', '/v1/auth/register', {
      email: `${displayName}@example.test`, password: 'a-test-password', displayName,
    });
    assert.equal(response.statusCode, 201);
    return response.json();
  };
  const alice = await register('Alice');
  const bob = await register('Bob');
  const chris = await register('Chris');
  const id = (user) => user.profile.profileId;
  const token = (user) => user.accessToken;
  const act = (sender, recipient, action, relationshipId) =>
    request('POST', `${base}/${id(recipient)}`, { action, relationshipId }, token(sender));
  const get = async (user) => {
    const response = await request('GET', base, undefined, token(user));
    assert.equal(response.statusCode, 200);
    assert.equal(response.headers['cache-control'], 'no-store');
    return response.json().contacts;
  };

  const transferRoot = '/v1/me/contact-transfers';
  const aliceKey = '1'.repeat(64);
  const bobKey = '2'.repeat(64);
  const issue = (issuer, ownKey = aliceKey, peerKey = bobKey) =>
    request('POST', transferRoot, { ownKey, peerKey }, issuer && token(issuer));
  const redeem = (receiver, code, ownKey = bobKey, peerKey = aliceKey) =>
    request('POST', transferRoot + '/redeem', { code, ownKey, peerKey }, receiver && token(receiver));
  const newCode = async () => {
    const response = await issue(alice);
    assert.equal(response.statusCode, 200);
    assert.equal(response.headers['cache-control'], 'no-store');
    assert.equal(response.json().expiresIn, 900);
    return response.json().code;
  };

  assert.equal((await issue(null)).statusCode, 401);
  assert.equal((await issue(alice, aliceKey, aliceKey)).statusCode, 400);
  const expiredCode = await newCode();
  await pool.query("UPDATE legacy_contact_transfers SET expires_at = now() - interval '1 second'");
  assert.equal((await redeem(bob, expiredCode)).statusCode, 404);
  const replacedCode = await newCode();
  const code = await newCode();
  assert.equal((await redeem(null, code)).statusCode, 401);
  assert.equal((await redeem(bob, replacedCode)).statusCode, 404);
  assert.equal((await redeem(alice, code)).statusCode, 404);
  assert.equal((await redeem(chris, code, '3'.repeat(64))).statusCode, 404);
  assert.deepEqual(await get(alice), []);

  assert.equal((await act(bob, alice, 'block')).statusCode, 204);
  assert.equal((await redeem(bob, code)).statusCode, 404);
  assert.equal((await act(bob, alice, 'unblock')).statusCode, 204);
  await request('PATCH', '/v1/me/profile', { visibility: 'private' }, token(alice));
  assert.equal((await act(bob, alice, 'request')).statusCode, 404);
  const attempts = await Promise.all(Array.from({ length: 5 }, () => redeem(bob, code)));
  assert.ok(attempts.every(({ statusCode }) => statusCode === 204));
  assert.equal((await redeem(chris, code)).statusCode, 404);
  const [friend] = await get(bob);
  assert.equal(friend.profileId, id(alice));
  assert.equal(friend.relation, 'friend');
  assert.equal(friend.relationshipId, (await get(alice))[0].relationshipId);

  const report = (reporter, target, clientId = randomUUID(), reason = 'harassment') =>
    request('POST', '/v1/me/profile-reports/' + id(target), { reason, clientId }, reporter && token(reporter));
  assert.equal((await report(null, alice)).statusCode, 401);
  assert.equal((await report(chris, alice)).statusCode, 404);
  assert.equal((await report(alice, alice)).statusCode, 404);
  assert.equal((await report(bob, alice, randomUUID(), 'unknown')).statusCode, 400);
  const reportId = randomUUID();
  assert.equal((await report(bob, alice, reportId)).statusCode, 204);
  const reports = await Promise.all([report(bob, alice, reportId), report(bob, alice, reportId), report(bob, alice)]);
  assert.ok(reports.every(({ statusCode }) => statusCode === 204));
  assert.equal((await report(bob, chris, reportId)).statusCode, 409);
  const [pending] = await listProfileReports(pool);
  assert.equal(pending.target_id, id(alice));
  assert.equal(pending.reporter_id, id(bob));
  assert.equal((await readProfileReport(pool, pending.id)).display_name, 'Alice');
  assert.equal((await resolveProfileReport(pool, pending.id, 'operator', 1)).resolution, 'suspend');
  assert.equal(await resolveProfileReport(pool, pending.id, 'another operator'), null);
  const denied = await request('POST', base + '/' + id(bob) + '/messages', {
    clientId: randomUUID(), body: 'Hello',
  }, token(alice));
  assert.equal(denied.statusCode, 403);
  assert.equal(denied.json().status, 'chat_suspended');
  assert.equal((await report(bob, alice, reportId)).statusCode, 204);
  assert.deepEqual(await listProfileReports(pool), []);

  assert.equal((await act(bob, alice, 'remove', friend.relationshipId)).statusCode, 204);
  assert.equal((await redeem(bob, code)).statusCode, 204);
  assert.deepEqual(await get(bob), []);
  assert.equal((await report(bob, alice, reportId)).statusCode, 204);
  assert.equal((await report(bob, alice)).statusCode, 404);
});
