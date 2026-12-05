import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';
import { exportAccountData } from '../dist/account-data.js';
const connectionString = process.env.TEST_DATABASE_URL;

test('account export is consistent and cancellable, deletion reauthenticates and cascades atomically', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async context => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const app = await buildApp({ checkDatabase: async () => {}, resolveGame: async () => null,
    resolveGameById: async () => null, nativeAuthPool: pool,
    accounts: { pool, authenticate: createNativeAuthenticator(pool) } });
  context.after(async () => {
    await app.close(); await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`); await admin.end();
  });
  await migrateDatabase(pool);
  const request = (method, url, user, payload) => app.inject({ method, url, payload,
    headers: user ? { authorization: 'Bearer ' + user.accessToken } : {} });
  const password = 'a-test-password';
  const register = async name => {
    const response = await request('POST', '/v1/auth/register', null, { email: `${name}@example.test`, password, displayName: name });
    assert.equal(response.statusCode, 201); return response.json();
  };
  const owner = await register('Owner');
  const peer = await register('Peer');
  const ownerId = owner.profile.profileId;
  const peerId = peer.profile.profileId;
  const accountId = (await pool.query('SELECT id FROM accounts WHERE profile_id = $1', [ownerId])).rows[0].id;
  const gameId = randomUUID();
  await pool.query("INSERT INTO catalog_games(id,title) VALUES ($1,'Fixture')", [gameId]);
  await pool.query(`INSERT INTO direct_messages(low_profile_id, high_profile_id, sender_id, client_id, body)
    SELECT LEAST($1::uuid,$2::uuid), GREATEST($1::uuid,$2::uuid), $1, gen_random_uuid(), repeat('own text',250)
    FROM generate_series(1,300)`, [ownerId, peerId]);
  await pool.query(`INSERT INTO direct_messages(low_profile_id, high_profile_id, sender_id, client_id, body)
    VALUES (LEAST($1::uuid,$2::uuid),GREATEST($1::uuid,$2::uuid),$2,gen_random_uuid(),'inaccessible peer text')`, [ownerId, peerId]);
  await pool.query(`INSERT INTO play_time_intervals VALUES ($1,$2,0,$3,100000,1000)`, [ownerId, randomUUID(), gameId]);
  await pool.query(`INSERT INTO wallet_verified_accounts(provider, subject, account_id) VALUES ('fixture','own-provider-id',$1)`, [accountId]);
  const objectId = randomUUID();
  const versionId = randomUUID();
  await pool.query("INSERT INTO cloud_save_streams(account_id,game_id,slot) VALUES ($1,$2,'default')", [accountId, gameId]);
  await pool.query("INSERT INTO cloud_save_objects(id,manifest,size_bytes,cleanup_after) VALUES ($1,'{}',0,NULL)", [objectId]);
  await pool.query(`INSERT INTO cloud_save_versions(account_id,game_id,slot,id,object_id,fingerprint,device,published)
    VALUES ($1,$2,'default',$3,$4,$5,'fixture',true)`, [accountId, gameId, versionId, objectId, 'a'.repeat(64)]);
  await pool.query("INSERT INTO catalog_lobby_modes VALUES ($1,'online_coop')", [gameId]);
  const lobby = (await request('POST', '/v1/lobbies', owner,
    { gameId, mode: 'online_coop', visibility: 'public', capacity: 4 })).json().id;
  const removal = { profileId: ownerId, password };

  assert.equal((await request('GET', '/v1/me/export')).statusCode, 401);
  const snapshot = exportAccountData(pool, ownerId);
  const iterator = snapshot[Symbol.asyncIterator]();
  const header = JSON.parse((await iterator.next()).value.toString());
  assert.equal(header.kind, 'header');
  await pool.query("UPDATE accounts SET display_name = 'Changed' WHERE profile_id = $1", [ownerId]);
  const original = [];
  for await (const chunk of iterator) original.push(JSON.parse(chunk.toString()));
  assert.equal(original.find(row => row.kind === 'profile').data.display_name, 'Owner');
  assert.equal(original.at(-1).kind, 'end');

  const exported = await request('GET', '/v1/me/export', owner);
  assert.equal(exported.statusCode, 200);
  assert.match(exported.headers['content-type'], /^application\/x-ndjson/);
  assert.equal(exported.headers['cache-control'], 'no-store');
  assert.match(exported.headers['content-disposition'], /attachment/);
  const lines = exported.body.trim().split('\n').map(line => JSON.parse(line));
  assert.equal(lines[0].profileId, ownerId);
  assert.equal(lines.at(-1).records, lines.length - 2);
  assert.equal(lines.find(row => row.kind === 'profile').data.display_name, 'Changed');
  assert.equal(lines.filter(row => row.kind === 'messages').length, 300);
  assert.ok(lines.some(row => row.kind === 'save_versions' && row.data.id === versionId));
  for (const secret of [owner.accessToken, peer.accessToken, 'password_hash', 'password_salt', 'token_hash', 'inaccessible peer text'])
    assert.ok(!exported.body.includes(secret));
  const peerExport = await request('GET', '/v1/me/export', peer);
  assert.ok(!peerExport.body.includes('own-provider-id'));

  const cancelPool = new pg.Pool({ connectionString, options: '-c search_path=' + schema, max: 1 });
  try {
    const stream = exportAccountData(cancelPool, ownerId);
    stream.on('error', () => {});
    const stopped = new Promise(resolve => stream.once('close', resolve));
    const next = stream[Symbol.asyncIterator]();
    await next.next(); await next.return(); await stopped;
    // A leaked read-only transaction would reject this write on the same connection.
    await cancelPool.query("UPDATE accounts SET display_name = 'Changed' WHERE profile_id = $1", [ownerId]);
  } finally { await cancelPool.end(); }

  assert.equal((await request('DELETE', '/v1/me', null, removal)).statusCode, 401);
  assert.equal((await request('DELETE', '/v1/me', peer, removal)).statusCode, 409);
  assert.equal((await request('DELETE', '/v1/me', owner, { ...removal, password: 'a-wrong-password' })).statusCode, 403);
  assert.equal((await request('DELETE', '/v1/me', owner, { ...removal, profileId: peerId })).statusCode, 409);
  await pool.query(`CREATE FUNCTION reject_fixture_deletion() RETURNS trigger LANGUAGE plpgsql AS $$
    BEGIN RAISE EXCEPTION 'fixture rollback'; END $$;
    CREATE TRIGGER reject_fixture_deletion BEFORE DELETE ON accounts FOR EACH ROW EXECUTE FUNCTION reject_fixture_deletion()`);
  assert.equal((await request('DELETE', '/v1/me', owner, removal)).statusCode, 503);
  assert.equal((await request('GET', '/v1/me', owner)).statusCode, 200);
  assert.equal((await pool.query('SELECT 1 FROM cloud_save_versions WHERE account_id = $1', [accountId])).rowCount, 1);
  await pool.query('DROP TRIGGER reject_fixture_deletion ON accounts');
  const race = await Promise.all([
    request('DELETE', '/v1/me', owner, removal),
    request('PUT', `/v1/lobbies/${lobby}/members/me`, peer, {}),
  ]);
  assert.equal(race[0].statusCode, 204);
  assert.ok([204,404].includes(race[1].statusCode));
  assert.equal((await request('GET', '/v1/me', owner)).statusCode, 401);
  assert.equal((await request('GET', '/v1/me/export', owner)).statusCode, 401);
  assert.equal((await request('GET', '/v1/me', peer)).statusCode, 200);
  for (const table of ['account_credentials','account_sessions','wallet_verified_accounts','cloud_save_versions','cloud_save_streams'])
    assert.equal((await pool.query(`SELECT 1 FROM ${table} WHERE account_id = $1`, [accountId])).rowCount, 0);
  assert.equal((await pool.query('SELECT 1 FROM direct_messages WHERE $1 IN (low_profile_id,high_profile_id)', [ownerId])).rowCount, 0);
  assert.equal((await pool.query('SELECT 1 FROM play_time_intervals WHERE profile_id = $1', [ownerId])).rowCount, 0);
  assert.equal((await pool.query('SELECT 1 FROM game_lobbies WHERE owner_id = $1', [ownerId])).rowCount, 0);
  const object = (await pool.query('SELECT cleanup_after FROM cloud_save_objects WHERE id = $1', [objectId])).rows[0];
  assert.ok(object.cleanup_after && Date.parse(object.cleanup_after) < Date.now() + 6 * 60_000);
});
