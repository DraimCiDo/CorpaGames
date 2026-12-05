import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('lobbies enforce publisher modes, admission, privacy and owner expiry', {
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

  const request = (method, url, user, payload) => app.inject({
    method, url, payload, headers: user ? { authorization: `Bearer ${user.accessToken}` } : {},
  });
  const register = async (displayName) => {
    const response = await request('POST', '/v1/auth/register', null, {
      displayName, email: `${displayName}@example.test`, password: 'a-test-password',
    });
    assert.equal(response.statusCode, 201);
    return response.json();
  };
  const [owner, bob, cara] = await Promise.all(['Owner', 'Bob', 'Cara'].map(register));
  for (const user of [bob, cara])
    assert.equal((await request('PATCH', '/v1/me/profile', user, { visibility: 'private' })).statusCode, 200);
  const { rows: [{ id: gameId }] } = await pool.query("INSERT INTO catalog_games (title) VALUES ('Fixture') RETURNING id");
  await pool.query("INSERT INTO catalog_lobby_modes (game_id, mode) VALUES ($1, 'online_coop')", [gameId]);
  const path = '/v1/lobbies';
  const discovery = `${path}?gameId=${gameId}`;
  const draft = { gameId, mode: 'online_coop', visibility: 'public', capacity: 2 };
  assert.equal((await request('GET', discovery)).statusCode, 401);
  assert.deepEqual((await request('GET', `${path}/modes?gameId=${gameId}`, bob)).json(), { modes: ['online_coop'] });
  assert.equal((await request('POST', path, owner, { ...draft, mode: 'lan' })).statusCode, 422);
  assert.equal((await request('POST', `/v1/me/friends/${bob.profile.profileId}`, owner, { action: 'block' })).statusCode, 404);

  const opened = await Promise.all([request('POST', path, owner, draft), request('POST', path, owner, draft)]);
  assert.deepEqual(opened.map(({ statusCode }) => statusCode).sort(), [200, 201]);
  const { id } = opened[0].json();
  assert.deepEqual(opened[1].json(), { id });
  const room = `${path}/${id}`;
  const membership = `${room}/members/me`;
  assert.equal((await request('POST', path, owner, { ...draft, capacity: 3 })).statusCode, 409);
  const publicList = await request('GET', discovery, bob);
  assert.equal(publicList.headers['cache-control'], 'no-store');
  assert.deepEqual(publicList.json().lobbies.map(({ id, memberCount, ownerId }) => [id, memberCount, ownerId]), [
    [id, 1, undefined],
  ]);
  assert.equal((await request('GET', room, bob)).statusCode, 404);
  assert.equal((await request('PUT', `${room}/heartbeat`, bob)).statusCode, 404);

  const participants = [bob, cara];
  const attempts = await Promise.all(participants.map(user => request('PUT', membership, user, {})));
  assert.deepEqual(attempts.map(result => result.statusCode).sort(), [204, 409]);
  const joined = participants[attempts.findIndex(result => result.statusCode === 204)];
  assert.equal((await request('PUT', membership, joined, {})).statusCode, 204);
  assert.equal((await request('PATCH', membership, joined, { ready: true })).statusCode, 204);
  const ownerView = (await request('GET', room, owner)).json();
  assert.equal(ownerView.ownerId, owner.profile.profileId);
  assert.deepEqual(ownerView.members, [
    { profileId: owner.profile.profileId, displayName: 'Owner', ready: false },
    { profileId: joined.profile.profileId, displayName: null, ready: true },
  ]);
  assert.equal((await request('POST', `/v1/me/friends/${joined.profile.profileId}`, owner, { action: 'block' })).statusCode, 204);
  assert.equal((await request('GET', room, joined)).statusCode, 404);
  assert.deepEqual((await request('GET', discovery, joined)).json(), { lobbies: [] });
  assert.deepEqual((await request('GET', '/v1/me/lobbies', owner)).json().lobbies.map(({ id, owned }) => [id, owned]), [[id, true]]);
  assert.deepEqual((await request('GET', room, owner)).json().members.map(({ profileId }) => profileId), [owner.profile.profileId]);
  assert.equal((await request('DELETE', membership, joined)).statusCode, 204);
  assert.equal((await request('DELETE', membership, owner)).statusCode, 204);
  assert.equal((await request('GET', room, owner)).statusCode, 404);

  const openedPrivate = await request('POST', path, cara, { ...draft, visibility: 'private' });
  assert.equal(openedPrivate.statusCode, 201);
  const privateId = openedPrivate.json().id;
  const privateRoom = `${path}/${privateId}`;
  const privateJoin = `${privateRoom}/members/me`;
  const invitePath = `${privateRoom}/invitations`;
  assert.deepEqual((await request('GET', discovery, bob)).json(), { lobbies: [] });
  assert.deepEqual((await request('GET', '/v1/me/lobbies', bob)).json(), { lobbies: [] });
  assert.equal((await request('PUT', privateJoin, bob, {})).statusCode, 404);
  assert.equal((await request('POST', invitePath, bob)).statusCode, 404);
  const invite = await request('POST', invitePath, cara);
  assert.equal(invite.statusCode, 201);
  const expiredCode = invite.json().code;
  const { rows: [stored] } = await pool.query('SELECT encode(invite_hash, \'hex\') AS hash FROM game_lobbies WHERE id = $1', [privateId]);
  assert.equal(stored.hash, createHash('sha256').update(expiredCode).digest('hex'));
  await pool.query("UPDATE game_lobbies SET invite_expires_at = clock_timestamp() - interval '1 second' WHERE id = $1", [privateId]);
  assert.equal((await request('PUT', privateJoin, bob, { code: expiredCode })).statusCode, 404);
  const firstRotation = (await request('POST', invitePath, cara)).json().code;
  const code = (await request('POST', invitePath, cara)).json().code;
  assert.notEqual(code, firstRotation);
  assert.equal((await request('PUT', privateJoin, bob, { code: firstRotation })).statusCode, 404);
  assert.equal((await request('PUT', privateJoin, bob, { code })).statusCode, 204);
  assert.deepEqual((await request('GET', '/v1/me/lobbies', bob)).json().lobbies.map(({ id }) => id), [privateId]);

  assert.equal((await request('PUT', `${privateRoom}/heartbeat`, cara)).statusCode, 200);
  await pool.query("UPDATE game_lobbies SET expires_at = clock_timestamp() - interval '1 second' WHERE id = $1", [privateId]);
  assert.equal((await request('GET', privateRoom, bob)).statusCode, 404);
  assert.equal((await request('PUT', `${privateRoom}/heartbeat`, cara)).statusCode, 404);
  const reopened = await request('POST', path, cara, draft);
  assert.equal(reopened.statusCode, 201);
  assert.notEqual(reopened.json().id, privateId);
  assert.equal((await request('DELETE', `${path}/${reopened.json().id}/members/me`, cara)).statusCode, 204);

  const friendsPath = '/v1/me/friends';
  const caraId = cara.profile.profileId;
  const bobId = bob.profile.profileId;
  await request('PATCH', '/v1/me/profile', bob, { visibility: 'public' });
  assert.equal((await request('POST', `${friendsPath}/${bobId}`, cara, { action: 'request' })).statusCode, 204);
  const [{ relationshipId }] = (await request('GET', friendsPath, bob)).json().contacts;
  assert.equal((await request('POST', `${friendsPath}/${caraId}`, bob, { action: 'accept', relationshipId })).statusCode, 204);
  const newRoom = (await request('POST', path, cara, { ...draft, visibility: 'private' })).json().id;
  const targeted = `${path}/${newRoom}/friend-invitations`;
  const inbox = '/v1/me/lobby-invitations';
  assert.equal((await request('POST', targeted, owner, { recipientId: bobId })).statusCode, 404);
  assert.equal((await request('POST', targeted, cara, { recipientId: owner.profile.profileId })).statusCode, 404);
  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 204);
  const [delivered] = (await request('GET', inbox, bob)).json().invitations;
  assert.equal(delivered.lobbyId, newRoom);
  assert.equal(delivered.senderName, 'Cara');
  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 204);
  assert.deepEqual((await request('GET', inbox, bob)).json().invitations, [delivered]);
  assert.deepEqual((await request('GET', inbox, owner)).json().invitations, []);
  const deliveredPath = `${inbox}/${delivered.id}`;
  assert.equal((await request('PUT', deliveredPath, owner)).statusCode, 404);
  assert.equal((await request('DELETE', deliveredPath, owner)).statusCode, 204);
  assert.equal((await request('PUT', deliveredPath, bob)).statusCode, 200);
  assert.deepEqual((await request('PUT', deliveredPath, bob)).json(), { lobbyId: newRoom });
  assert.deepEqual((await request('GET', inbox, bob)).json().invitations, []);
  assert.equal((await request('DELETE', `${path}/${newRoom}/members/me`, bob)).statusCode, 204);
  assert.equal((await request('PUT', deliveredPath, bob)).statusCode, 404);

  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 204);
  const [declined] = (await request('GET', inbox, bob)).json().invitations;
  assert.notEqual(declined.id, delivered.id);
  assert.equal((await request('DELETE', `${inbox}/${declined.id}`, bob)).statusCode, 204);
  assert.equal((await request('PUT', `${inbox}/${declined.id}`, bob)).statusCode, 404);
  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 204);
  const [expires] = (await request('GET', inbox, bob)).json().invitations;
  await pool.query("UPDATE game_lobby_invitations SET expires_at = clock_timestamp() - interval '1 second' WHERE id = $1", [expires.id]);
  assert.equal((await request('PUT', `${inbox}/${expires.id}`, bob)).statusCode, 404);
  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 204);
  const [revoked] = (await request('GET', inbox, bob)).json().invitations;
  assert.equal((await request('POST', `${friendsPath}/${caraId}`, bob, { action: 'block' })).statusCode, 204);
  assert.deepEqual((await request('GET', inbox, bob)).json().invitations, []);
  assert.equal((await request('PUT', `${inbox}/${revoked.id}`, bob)).statusCode, 404);
  assert.equal((await request('POST', targeted, cara, { recipientId: bobId })).statusCode, 404);
});
