import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { test } from 'node:test';
import { once } from 'node:events';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { importLobbyCompatibility } from '../dist/lobby-compatibility.js';
import { importLobbyModes } from '../dist/import-lobby-modes.js';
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
  const sockets = [];
  context.after(async () => {
    for (const socket of sockets) socket.terminate();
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
  await pool.query("INSERT INTO catalog_game_references (namespace, external_id, game_id) VALUES ('steam', '730', $1)", [gameId]);
  const path = '/v1/lobbies';
  const discovery = `${path}?gameId=${gameId}`;
  const draft = { gameId, mode: 'online_coop', visibility: 'public', capacity: 2 };
  assert.equal((await request('GET', discovery)).statusCode, 401);
  assert.equal((await request('GET', `${path}/compatibility?gameId=${gameId}`)).statusCode, 401);
  assert.deepEqual((await request('GET', `${path}/compatibility?gameId=${gameId}`, bob)).json(), { entries: [], declarations: [] });
  assert.deepEqual((await request('GET', `${path}/modes?gameId=${gameId}`, bob)).json(), { modes: ['online_coop'] });
  const publisherMode = { mode: 'online_coop', edition: 'Standard', store: 'standalone', platform: 'linux',
    publisher: 'Fixture publisher', crossplay: '', evidenceUrl: 'https://example.test/coop', recordedAt: '2026-01-01T00:00:00.000Z' };
  await importLobbyModes(pool, [{ gameId, modes: ['online_coop'], declarations: [publisherMode] }]);
  assert.deepEqual((await request('GET', `${path}/compatibility?gameId=${gameId}`, bob)).json(), { entries: [], declarations: [publisherMode] });

  assert.equal((await request('POST', path, owner, { ...draft, mode: 'lan' })).statusCode, 422);
  assert.equal((await request('POST', `/v1/me/friends/${bob.profile.profileId}`, owner, { action: 'block' })).statusCode, 404);

  const opened = await Promise.all([request('POST', path, owner, draft), request('POST', path, owner, draft)]);
  assert.deepEqual(opened.map(({ statusCode }) => statusCode).sort(), [200, 201]);
  const { id } = opened[0].json();
  assert.deepEqual(opened[1].json(), { id });
  const room = `${path}/${id}`;
  const membership = `${room}/members/me`;
  const selectedSetup = { edition: 'Standard', store: 'standalone', platform: 'linux', build: '1.0', runtime: 'native' };
  const compatibility = { ...selectedSetup, gameId, mode: 'online_coop', status: 'manual', instructions: 'Join manually.',
    evidenceUrl: 'https://example.test/coop', testedAt: '2026-01-01T00:00:00Z' };
  await importLobbyCompatibility(pool, [compatibility]);
  assert.equal((await request('PUT', `${room}/setup`, bob, selectedSetup)).statusCode, 404);
  assert.equal((await request('PUT', `${room}/setup`, owner, { ...selectedSetup, build: 'unknown' })).statusCode, 404);
  assert.equal((await request('PUT', `${room}/setup`, owner, selectedSetup)).statusCode, 204);
  assert.equal((await request('GET', room, owner)).json().setup.build, '1.0');
  await importLobbyCompatibility(pool, [{ ...compatibility, status: 'pending' }]);
  assert.equal((await request('GET', room, owner)).json().setup, null);
  await importLobbyCompatibility(pool, [compatibility]);
  const connection = `${room}/connection`;
  const invitation = 'steam://joinlobby/730/109775241012345678/76561198012345678';
  assert.equal((await request('PUT', connection, null, { invitation })).statusCode, 401);
  assert.equal((await request('PUT', connection, bob, { invitation })).statusCode, 404);
  assert.equal((await request('PUT', connection, owner, { invitation: invitation.replace('/730/', '/440/') })).statusCode, 404);
  assert.equal((await request('PUT', connection, owner, { invitation: invitation + '?run=evil' })).statusCode, 400);
  assert.equal((await request('PUT', connection, owner, { invitation })).statusCode, 204);
  assert.equal((await request('GET', room, owner)).json().steamInvitation, invitation);
  assert.equal((await request('GET', discovery, bob)).json().lobbies[0].steamInvitation, undefined);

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
  assert.equal((await request('GET', room, joined)).json().steamInvitation, invitation);
  assert.equal((await request('PUT', connection, joined, { invitation: '' })).statusCode, 404);
  assert.equal((await request('PUT', connection, owner, { invitation: '' })).statusCode, 204);
  assert.equal((await request('GET', room, joined)).json().steamInvitation, null);

  const messages = `${room}/messages`;
  const send = (user, body, clientId = randomUUID()) => request('POST', messages, user, { clientId, body });
  const outsider = participants.find(user => user !== joined);
  assert.equal((await send(outsider, 'No admission')).statusCode, 404);
  assert.equal((await send(joined, '  ')).statusCode, 400);
  assert.equal((await send(joined, 'x'.repeat(2001))).statusCode, 400);
  const socket = await app.injectWS('/v1/me/chat-notifications', {
    headers: { authorization: `Bearer ${owner.accessToken}` },
  });
  sockets.push(socket);
  const changed = once(socket, 'message', { signal: AbortSignal.timeout(2500) });
  const clientId = randomUUID();
  const sent = await Promise.all(Array.from({ length: 4 }, () => send(joined, 'Hello <b>room</b>!', clientId)));
  assert.deepEqual(sent.map(response => response.statusCode).sort(), [200, 200, 200, 201]);
  assert.deepEqual(JSON.parse((await changed)[0].toString()), { type: 'lobbies_changed' });
  assert.equal(new Set(sent.map(response => response.json().id)).size, 1);
  assert.equal((await send(joined, 'Different body', clientId)).statusCode, 409);
  const history = (await request('GET', room, owner)).json().messages;
  assert.equal(history.length, 1);
  assert.equal(history[0].body, 'Hello <b>room</b>!');
  assert.equal(history[0].senderId, joined.profile.profileId);
  assert.equal(history[0].clientId, clientId);
  await pool.query("UPDATE accounts SET chat_send_suspended_until = clock_timestamp() + interval '1 minute' WHERE profile_id = $1",
    [joined.profile.profileId]);
  assert.equal((await send(joined, 'Suspended')).statusCode, 403);
  assert.equal((await send(joined, 'Hello <b>room</b>!', clientId)).statusCode, 200);
  await pool.query('UPDATE accounts SET chat_send_suspended_until = NULL WHERE profile_id = $1', [joined.profile.profileId]);
  for (let i = 0; i < 29; i++) assert.equal((await send(joined, `Message ${i}`)).statusCode, 201);
  const limited = await send(joined, 'Too fast');
  assert.equal(limited.statusCode, 429);
  assert.equal(limited.headers['retry-after'], '60');
  socket.close();

  assert.equal((await request('PATCH', membership, joined, { ready: true })).statusCode, 204);
  const ownerView = (await request('GET', room, owner)).json();
  assert.equal(ownerView.ownerId, owner.profile.profileId);
  assert.deepEqual(ownerView.members, [
    { profileId: owner.profile.profileId, displayName: 'Owner', ready: false },
    { profileId: joined.profile.profileId, displayName: null, ready: true },
  ]);
  assert.equal((await request('PUT', `${room}/setup`, owner, selectedSetup)).statusCode, 204);
  assert.ok((await request('GET', room, owner)).json().members.every(member => !member.ready));
  assert.equal((await request('POST', `/v1/me/friends/${joined.profile.profileId}`, owner, { action: 'block' })).statusCode, 204);
  assert.equal((await request('GET', room, joined)).statusCode, 404);
  assert.equal((await send(joined, 'Blocked')).statusCode, 404);
  assert.deepEqual((await request('GET', room, owner)).json().messages, []);
  assert.deepEqual((await request('GET', discovery, joined)).json(), { lobbies: [] });
  assert.deepEqual((await request('GET', '/v1/me/lobbies', owner)).json().lobbies.map(({ id, owned }) => [id, owned]), [[id, true]]);
  assert.deepEqual((await request('GET', room, owner)).json().members.map(({ profileId }) => profileId), [owner.profile.profileId]);
  assert.equal((await request('DELETE', membership, joined)).statusCode, 204);
  assert.equal((await request('DELETE', membership, owner)).statusCode, 204);
  assert.equal((await request('GET', room, owner)).statusCode, 404);
  assert.equal((await pool.query('SELECT 1 FROM game_lobby_messages WHERE lobby_id = $1', [id])).rowCount, 0);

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
