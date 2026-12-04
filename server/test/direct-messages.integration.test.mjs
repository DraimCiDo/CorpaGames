import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { once } from 'node:events';
import { test } from 'node:test';
import pg from 'pg';
import { listChatReports, readChatReport, resolveChatReport } from '../dist/chat-moderation.js';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('direct messages recover by cursor, deduplicate sends and synchronize reads between devices', {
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

  const chat = (peer) => `${base}/${id(peer)}/messages`;
  const send = (sender, peer, body, clientId = randomUUID()) =>
    request('POST', chat(peer), { body, clientId }, token(sender));
  const history = (reader, peer, query = '') => request('GET', chat(peer) + query, undefined, token(reader));
  const markRead = (reader, peer, through) =>
    request('PUT', chat(peer) + '/read', { through }, token(reader));

  assert.equal((await request('GET', chat(bob))).statusCode, 401);
  assert.equal((await send(alice, bob, 'Before acceptance')).statusCode, 404);
  assert.equal((await act(alice, bob, 'request')).statusCode, 204);
  assert.equal((await history(bob, alice)).statusCode, 404);
  assert.equal((await act(bob, alice, 'accept', (await get(bob))[0].relationshipId)).statusCode, 204);
  assert.equal((await send(alice, bob, '  ')).statusCode, 400);
  assert.equal((await send(alice, bob, 'x'.repeat(2001))).statusCode, 400);
  assert.equal((await history(bob, alice, '?after=0&before=2')).statusCode, 400);
  assert.equal((await history(bob, alice, '?after=99999999999999999999')).statusCode, 400);

  const notifications = '/v1/me/chat-notifications';
  await assert.rejects(app.injectWS(notifications), /401/);
  const connect = async (user) => {
    const socket = await app.injectWS(notifications, { headers: { authorization: 'Bearer ' + token(user) } });
    sockets.push(socket);
    return socket;
  };
  const receive = (socket) => once(socket, 'message', { signal: AbortSignal.timeout(2500) })
    .then(([data]) => JSON.parse(data.toString()));
  const bobSocket = await connect(bob);
  const firstNotification = receive(bobSocket);

  const firstClientId = randomUUID();
  const copies = await Promise.all(Array.from({ length: 5 }, () => send(alice, bob, 'Hello!', firstClientId)));
  assert.deepEqual(copies.map(({ statusCode }) => statusCode).sort(), [200, 200, 200, 200, 201]);
  assert.deepEqual(await firstNotification, { type: 'chat_changed' });
  assert.equal((await get(bob))[0].unreadMessages, 1);
  const disconnected = once(bobSocket, 'close');
  bobSocket.close();
  await disconnected;
  const first = copies[0].json();
  assert.ok(copies.every((response) => response.json().id === first.id));
  assert.deepEqual(Object.keys(first).sort(), ['body', 'clientId', 'id', 'senderId', 'sentAt']);
  assert.equal((await send(alice, bob, 'Different text', firstClientId)).statusCode, 409);
  const secondResponse = await send(bob, alice, 'Hi Alice!');
  assert.equal(secondResponse.statusCode, 201);
  const second = secondResponse.json();
  const thirdResponse = await send(alice, bob, 'Next message');
  assert.equal(thirdResponse.statusCode, 201);
  const third = thirdResponse.json();

  assert.equal((await history(chris, alice)).statusCode, 404);
  assert.equal((await markRead(chris, alice, third.id)).statusCode, 404);
  assert.equal((await markRead(bob, alice, '0')).statusCode, 422);
  assert.deepEqual((await history(bob, alice, '?limit=2')).json(), {
    messages: [second, third], hasMore: true, lastReadId: '0', unread: 2,
  });
  assert.deepEqual((await history(bob, alice, '?before=' + second.id)).json(), {
    messages: [first], hasMore: false, lastReadId: '0', unread: 2,
  });
  assert.deepEqual((await history(bob, alice, '?after=' + first.id + '&limit=1')).json(), {
    messages: [second], hasMore: true, lastReadId: '0', unread: 2,
  });
  const reconnected = await connect(bob);
  assert.equal((await get(bob))[0].unreadMessages, 2);
  assert.deepEqual((await history(bob, alice, '?after=' + second.id)).json(), {
    messages: [third], hasMore: false, lastReadId: '0', unread: 2,
  });

  const login = await request('POST', '/v1/auth/login', {
    email: 'Bob@example.test', password: 'a-test-password',
  });
  assert.equal(login.statusCode, 200);
  const readNotification = receive(reconnected);
  assert.equal((await markRead(bob, alice, third.id)).statusCode, 204);
  assert.deepEqual(await readNotification, { type: 'chat_changed' });
  assert.equal((await get(login.json()))[0].unreadMessages, 0);
  assert.equal((await markRead(login.json(), alice, first.id)).statusCode, 204);
  assert.deepEqual((await history(login.json(), alice, '?after=' + third.id)).json(), {
    messages: [], hasMore: false, lastReadId: third.id, unread: 0,
  });
  assert.equal((await history(alice, bob)).json().unread, 1);

  const revokedSocket = await connect(login.json());
  const revokedClose = once(revokedSocket, 'close', { signal: AbortSignal.timeout(2500) });
  assert.equal((await request('DELETE', '/v1/auth/session', undefined, token(login.json()))).statusCode, 204);
  assert.equal((await markRead(bob, alice, third.id)).statusCode, 204);
  assert.equal((await revokedClose)[0], 1008);

  const burst = await Promise.all(Array.from({ length: 30 }, () => send(alice, bob, 'Burst')));
  assert.equal(burst.filter(({ statusCode }) => statusCode === 201).length, 28);
  assert.equal(burst.filter(({ statusCode }) => statusCode === 429).length, 2);
  assert.equal((await send(alice, bob, 'Hello!', firstClientId)).statusCode, 200);

  assert.equal((await act(bob, alice, 'block')).statusCode, 204);
  assert.equal((await get(bob))[0].unreadMessages, 0);
  reconnected.send(JSON.stringify({ type: 'send', body: 'unsupported' }));
  assert.equal((await once(reconnected, 'close', { signal: AbortSignal.timeout(2500) }))[0], 1008);
  assert.equal((await send(alice, bob, 'Hello!', firstClientId)).statusCode, 404);
  assert.equal((await send(bob, alice, 'Blocked')).statusCode, 404);
  assert.equal((await markRead(bob, alice, third.id)).statusCode, 404);
  assert.equal((await history(alice, bob)).statusCode, 404);
  assert.equal((await act(bob, alice, 'unblock')).statusCode, 204);
  assert.equal((await history(bob, alice)).statusCode, 404);

  const report = (user, messageId, reason = 'harassment') =>
    request('POST', '/v1/me/chat-reports/' + messageId, { reason }, user && token(user));
  assert.equal((await report(null, first.id)).statusCode, 401);
  assert.equal((await report(bob, first.id, 'unsupported')).statusCode, 400);
  assert.equal((await report(chris, first.id)).statusCode, 404);
  assert.equal((await report(alice, first.id)).statusCode, 404);
  const copiesOfReport = await Promise.all(Array.from({ length: 5 }, () => report(bob, first.id)));
  assert.ok(copiesOfReport.every(({ statusCode }) => statusCode === 204));
  assert.equal((await listChatReports(pool)).length, 1);
  assert.equal((await readChatReport(pool, first.id)).body, 'Hello!');

  const extraMessages = burst.filter(({ statusCode }) => statusCode === 201).map((response) => response.json());
  const reported = await Promise.all(extraMessages.slice(0, 10).map(({ id: messageId }) => report(bob, messageId)));
  assert.equal(reported.filter(({ statusCode }) => statusCode === 204).length, 9);
  assert.equal(reported.filter(({ statusCode }) => statusCode === 429).length, 1);
  assert.equal((await report(bob, first.id, 'spam')).statusCode, 204);
  assert.equal((await readChatReport(pool, first.id)).reason, 'harassment');

  assert.equal((await report(alice, second.id, 'other')).statusCode, 204);
  const [dismissed, duplicateDismissal] = await Promise.all([
    resolveChatReport(pool, second.id, 'operator'),
    resolveChatReport(pool, second.id, 'operator'),
  ]);
  assert.equal([dismissed, duplicateDismissal].filter((result) => result?.resolution === 'dismiss').length, 1);
  assert.equal([dismissed, duplicateDismissal].filter((result) => result === null).length, 1);

  assert.equal((await act(bob, alice, 'request')).statusCode, 204);
  const friendship = (await get(alice))[0].relationshipId;
  assert.equal((await act(alice, bob, 'accept', friendship)).statusCode, 204);
  assert.equal((await resolveChatReport(pool, first.id, 'operator', 2)).resolution, 'suspend');
  const denied = await send(alice, bob, 'A new message');
  assert.equal(denied.statusCode, 403);
  assert.equal(denied.json().status, 'chat_suspended');
  assert.equal((await send(alice, bob, 'Hello!', firstClientId)).statusCode, 200);
  assert.equal((await history(alice, bob)).statusCode, 200);
  assert.equal((await listChatReports(pool)).length, 9);
  await pool.query("UPDATE accounts SET chat_send_suspended_until = now() - interval '1 second' WHERE profile_id = $1", [id(alice)]);
  await pool.query("UPDATE direct_messages SET sent_at = now() - interval '2 minutes' WHERE sender_id = $1", [id(alice)]);
  assert.equal((await send(alice, bob, 'Suspension expired')).statusCode, 201);
});
