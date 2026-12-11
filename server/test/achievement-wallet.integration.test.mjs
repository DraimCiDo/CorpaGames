import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { registerWalletAchievement, linkVerifiedWalletAccount, recordVerifiedUnlock, reverseWalletAward } from '../dist/achievement-wallet.js';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('verified achievement wallet isolates accounts and journals an unlock once across providers', {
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
  const register = async (displayName) => {
    const response = await request('POST', '/v1/auth/register', {
      email: `${displayName}@example.test`, password: 'a-test-password', displayName,
    });
    assert.equal(response.statusCode, 201);
    return response.json();
  };
  const alice = await register('Alice');
  const bob = await register('Bob');
  const wallet = async (user, before) => {
    const response = await request('GET', before ? `/v1/me/wallet?before=${before}` : '/v1/me/wallet',
      undefined, user.accessToken);
    assert.equal(response.statusCode, 200, response.body);
    assert.equal(response.headers['cache-control'], 'no-store');
    return response.json();
  };
  const empty = { balance: '0', entries: [], nextBefore: null };
  assert.equal((await request('GET', '/v1/me/wallet')).statusCode, 401);
  assert.equal((await request('GET', '/v1/me/wallet?before=9223372036854775808', undefined, alice.accessToken)).statusCode, 400);
  assert.equal((await request('GET', '/v1/me/wallet?before=-1', undefined, alice.accessToken)).statusCode, 400);
  assert.equal((await request('POST', '/v1/me/wallet', { delta: 100 }, alice.accessToken)).statusCode, 404);
  assert.equal((await request('PUT', '/v1/me/achievement-progress/steam/440',
    { unlockedIds: ['RARE'], points: 999 }, alice.accessToken)).statusCode, 200);
  assert.deepEqual(await wallet(alice), empty);

  const { rows: [{ id: gameId }] } = await pool.query("INSERT INTO catalog_games (title) VALUES ('Fixture game') RETURNING id");
  const primary = { provider: 'fixture', externalGameId: 'native-game', externalAchievementId: 'RARE' };
  const alternate = { provider: 'other-fixture', externalGameId: 'edition', externalAchievementId: 'badge' };
  const mapping = { id: randomUUID(), gameId, title: 'Rare award', references: [primary, alternate] };
  await registerWalletAchievement(pool, mapping);
  await registerWalletAchievement(pool, mapping);
  await assert.rejects(registerWalletAchievement(pool, { ...mapping, id: randomUUID() }), /Conflicting achievement reference/);
  const miss = { status: 'ineligible' };
  const event = { ...primary, subject: 'verified-alice', evidenceId: 'proof-1', rarityPercent: 22,
    unlockedAt: new Date().toISOString() };
  assert.deepEqual(await recordVerifiedUnlock(pool, event), miss);
  const links = await Promise.all([
    linkVerifiedWalletAccount(pool, alice.profile.profileId, primary.provider, 'verified-alice'),
    linkVerifiedWalletAccount(pool, alice.profile.profileId, alternate.provider, 'alternate-alice'),
    linkVerifiedWalletAccount(pool, bob.profile.profileId, primary.provider, 'verified-bob'),
    linkVerifiedWalletAccount(pool, bob.profile.profileId, alternate.provider, 'alternate-bob'),
  ]);
  assert.deepEqual(links, [true, true, true, true]);
  assert.equal(await linkVerifiedWalletAccount(pool, bob.profile.profileId, primary.provider, 'verified-alice'), false);
  assert.deepEqual(await recordVerifiedUnlock(pool, { ...event, unlockedAt: '2020-01-01T00:00:00.000Z' }), miss);
  const { rows: [{ now }] } = await pool.query(`
    SELECT to_char(clock_timestamp() AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS.US"Z"') AS now
  `);
  const verified = { ...event, unlockedAt: now };
  await assert.rejects(recordVerifiedUnlock(pool, { ...verified, rarityPercent: 101 }), RangeError);
  assert.deepEqual(await recordVerifiedUnlock(pool, { ...verified, externalAchievementId: 'UNKNOWN' }), miss);
  assert.deepEqual(await recordVerifiedUnlock(pool, { ...verified, unlockedAt: '9999-12-31T23:59:59.000Z' }), miss);
  assert.equal(await linkVerifiedWalletAccount(pool, alice.profile.profileId, primary.provider, 'verified-alice'), true);

  const otherEvent = { ...verified, ...alternate, subject: 'alternate-alice', evidenceId: 'proof-2' };
  const awards = await Promise.all([verified, otherEvent, verified, otherEvent].map(unlock => recordVerifiedUnlock(pool, unlock)));
  assert.deepEqual(awards.map(result => result.status).sort(), ['already_recorded', 'already_recorded', 'already_recorded', 'awarded']);
  const { entryId } = awards.find(result => result.status === 'awarded');
  const committed = awards[0].status === 'awarded' || awards[2].status === 'awarded' ? verified : otherEvent;
  const bobSubject = committed.provider === primary.provider ? 'verified-bob' : 'alternate-bob';
  assert.deepEqual(await recordVerifiedUnlock(pool, { ...committed, subject: bobSubject }), { status: 'already_recorded' });
  const first = await wallet(alice);
  assert.equal(first.balance, '8');
  assert.equal(first.entries.length, 1);
  assert.equal(first.nextBefore, null);
  assert.deepEqual(first.entries[0], {
    id: entryId, delta: 8, game: 'Fixture game', achievement: 'Rare award', policyVersion: 1,
    reversesId: null, recordedAt: first.entries[0].recordedAt,
  });
  assert.ok(Number.isFinite(Date.parse(first.entries[0].recordedAt)));
  assert.deepEqual(await wallet(bob), empty);
  assert.deepEqual(await recordVerifiedUnlock(pool, { ...committed, rarityPercent: 1 }), { status: 'already_recorded' });
  assert.equal((await wallet(alice)).balance, '8');

  const reversals = await Promise.all([
    reverseWalletAward(pool, entryId, 'reviewer', 'Invalid fixture proof'),
    reverseWalletAward(pool, entryId, 'reviewer', 'Invalid fixture proof'),
  ]);
  const reversal = reversals.find(Boolean);
  assert.equal(reversals.filter(Boolean).length, 1);
  assert.equal(await reverseWalletAward(pool, reversal, 'reviewer', 'Invalid target'), null);
  const corrected = await wallet(alice);
  assert.equal(corrected.balance, '0');
  assert.deepEqual(corrected.entries.map(({ id, delta, reversesId }) => [id, delta, reversesId]),
    [[reversal, -8, entryId], [entryId, 8, null]]);
  assert.deepEqual(await recordVerifiedUnlock(pool, committed), { status: 'already_recorded' });

  for (let index = 0; index < 24; index++) {
    const reference = { ...primary, externalAchievementId: `fixture-${index}` };
    await registerWalletAchievement(pool, { ...mapping, id: randomUUID(), references: [reference] });
    assert.equal((await recordVerifiedUnlock(pool, {
      ...verified, ...reference, evidenceId: `page-proof-${index}`, rarityPercent: 100,
    })).status, 'awarded');
  }
  const page = await wallet(alice);
  assert.equal(page.balance, '24');
  assert.equal(page.entries.length, 25);
  assert.equal(page.nextBefore, reversal);
  const previous = await wallet(alice, page.nextBefore);
  assert.equal(previous.balance, '24');
  assert.deepEqual(previous.entries, first.entries);
  assert.equal(previous.nextBefore, null);
  assert.deepEqual(await wallet(bob, page.nextBefore), empty);
});
