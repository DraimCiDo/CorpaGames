import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('account friend requests are directional, safe to retry and revoked by blocking', {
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

  assert.equal((await request('GET', base)).statusCode, 401);
  assert.equal((await request('POST', `${base}/${id(bob)}`, { action: 'request' })).statusCode, 401);
  assert.equal((await act(alice, alice, 'request')).statusCode, 400);
  const lookup = await request('GET', `${base}/${id(bob).toUpperCase()}`, undefined, token(alice));
  assert.deepEqual(lookup.json(), { profileId: id(bob), displayName: 'Bob' });
  assert.equal((await request('PATCH', '/v1/me/profile', { visibility: 'private' }, token(chris))).statusCode, 200);
  assert.equal((await request('GET', `${base}/${id(chris)}`, undefined, token(alice))).statusCode, 404);
  assert.equal((await act(alice, chris, 'request')).statusCode, 404);

  const incoming = await Promise.all([act(alice, bob, 'request'), act(bob, alice, 'request')]);
  assert.deepEqual(incoming.map(({ statusCode }) => statusCode).sort(), [204, 409]);
  const sender = incoming[0].statusCode === 204 ? alice : bob;
  const receiver = sender === alice ? bob : alice;
  const transmitted = await Promise.all(Array.from({ length: 5 }, () => act(sender, receiver, 'request')));
  assert.ok(transmitted.every(({ statusCode }) => statusCode === 204));
  const [outbound] = await get(sender);
  const [inbound] = await get(receiver);
  assert.equal(outbound.relation, 'outgoing');
  assert.equal(inbound.relation, 'incoming');
  assert.equal(outbound.relationshipId, inbound.relationshipId);
  assert.equal((await act(sender, receiver, 'accept', outbound.relationshipId)).statusCode, 409);
  assert.equal((await act(chris, sender, 'accept', outbound.relationshipId)).statusCode, 404);

  assert.equal((await act(receiver, sender, 'remove', inbound.relationshipId)).statusCode, 204);
  assert.deepEqual(await get(sender), []);
  assert.equal((await act(sender, receiver, 'request')).statusCode, 204);
  const [newRequest] = await get(receiver);
  assert.notEqual(newRequest.relationshipId, inbound.relationshipId);
  assert.equal((await act(receiver, sender, 'remove', inbound.relationshipId)).statusCode, 204);
  assert.equal((await act(receiver, sender, 'accept', inbound.relationshipId)).statusCode, 404);
  assert.equal((await act(receiver, sender, 'accept', newRequest.relationshipId)).statusCode, 204);
  assert.equal((await act(receiver, sender, 'accept', newRequest.relationshipId)).statusCode, 204);
  assert.equal((await get(sender))[0].relation, 'friend');
  assert.equal((await get(receiver))[0].relation, 'friend');

  const progressPath = '/v1/me/achievement-progress/steam/440';
  const progress = (user) => request('GET', progressPath, undefined, token(user));
  assert.equal((await request('GET', progressPath)).statusCode, 401);
  assert.deepEqual((await progress(receiver)).json(), { shared: false, friends: [] });
  assert.equal((await request('PUT', progressPath, { unlockedIds: ['RARE', 'RARE'] }, token(sender))).statusCode, 400);
  assert.equal((await request('PUT', progressPath, { points: 999 }, token(sender))).statusCode, 400);
  assert.equal((await request('PUT', progressPath, { unlockedIds: ['RARE'] }, token(sender))).statusCode, 200);
  assert.deepEqual((await progress(receiver)).json().friends, [
    { profileId: id(sender), displayName: sender.profile.displayName, unlockedIds: ['RARE'] },
  ]);
  assert.deepEqual((await progress(chris)).json().friends, []);
  assert.equal((await request('DELETE', progressPath, undefined, token(sender))).statusCode, 200);
  assert.deepEqual((await progress(receiver)).json().friends, []);
  assert.equal((await request('PUT', progressPath, { unlockedIds: ['RARE'] }, token(sender))).statusCode, 200);

  await request('PUT', '/v1/me/activity-visibility', { shareLauncherActivity: true, sharePlayTime: false }, token(sender));
  assert.equal((await request('PUT', '/v1/me/launcher-presence', { gameId: null }, token(sender))).statusCode, 204);
  assert.deepEqual((await get(receiver))[0].activity, { online: true, game: null });
  assert.equal((await get(sender))[0].activity, null);

  const profilePath = '/v1/profiles/' + id(sender);
  const profileFor = (viewer) => request('GET', profilePath, undefined, viewer && token(viewer));
  const setVisibility = (visibility) =>
    request('PATCH', '/v1/me/profile', { visibility }, token(sender));

  assert.equal((await setVisibility('friends')).statusCode, 200);
  assert.equal((await profileFor()).statusCode, 404);
  assert.equal((await profileFor(chris)).statusCode, 404);
  assert.equal((await profileFor(sender)).statusCode, 200);
  const connectedProfile = await profileFor(receiver);
  assert.equal(connectedProfile.statusCode, 200);
  assert.equal(connectedProfile.headers['cache-control'], 'no-store');
  assert.equal(connectedProfile.headers.vary, 'Authorization');
  assert.deepEqual(connectedProfile.json().activity, { online: true, game: null });
  assert.equal(connectedProfile.json().playTimeMilliseconds, undefined);
  const [friendOnly] = await get(receiver);
  assert.equal(friendOnly.publicProfile, false);
  assert.equal(friendOnly.canViewProfile, true);
  assert.deepEqual(friendOnly.activity, { online: true, game: null });

  assert.equal((await request('PUT', '/v1/me/activity-visibility', {
    shareLauncherActivity: false, sharePlayTime: true,
  }, token(sender))).statusCode, 200);
  assert.equal((await profileFor(receiver)).json().playTimeMilliseconds, 0);
  assert.equal((await profileFor(receiver)).json().activity, undefined);
  assert.equal((await setVisibility('private')).statusCode, 200);
  assert.deepEqual((await progress(receiver)).json().friends, []);
  assert.equal((await profileFor(receiver)).statusCode, 404);
  assert.equal((await get(receiver))[0].canViewProfile, false);
  assert.equal((await setVisibility('friends')).statusCode, 200);

  assert.equal((await act(sender, receiver, 'block')).statusCode, 204);
  assert.equal((await setVisibility('public')).statusCode, 200);
  assert.equal((await profileFor(receiver)).statusCode, 404);
  assert.equal((await profileFor()).statusCode, 200);
  assert.equal((await setVisibility('friends')).statusCode, 200);
  assert.deepEqual((await progress(receiver)).json().friends, []);
  assert.equal((await get(sender))[0].relation, 'blocked');
  assert.equal((await profileFor(receiver)).statusCode, 404);
  assert.deepEqual(await get(receiver), []);
  assert.equal((await request('GET', `${base}/${id(sender)}`, undefined, token(receiver))).statusCode, 404);
  assert.equal((await act(receiver, sender, 'request')).statusCode, 404);
  assert.equal((await act(receiver, sender, 'unblock')).statusCode, 204);
  assert.equal((await act(receiver, sender, 'request')).statusCode, 404);
  assert.equal((await act(sender, receiver, 'unblock')).statusCode, 204);
  assert.deepEqual(await get(sender), []);
  assert.equal((await profileFor(receiver)).statusCode, 404);
  assert.equal((await setVisibility('public')).statusCode, 200);
  assert.equal((await act(receiver, sender, 'request')).statusCode, 204);
  assert.equal((await setVisibility('friends')).statusCode, 200);
  assert.equal((await profileFor(receiver)).statusCode, 404);
  assert.equal((await get(receiver))[0].canViewProfile, false);

  const secondSession = await request('POST', '/v1/auth/login', {
    email: `${sender.profile.displayName}@example.test`, password: 'a-test-password',
  });
  assert.equal(secondSession.statusCode, 200);
  assert.equal((await get(secondSession.json()))[0].relation, 'incoming');
  assert.deepEqual(await get(chris), []);
});

test('nickname search returns bounded public matches without exposing blocked or private accounts', {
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
  const registration = await app.inject({ method: 'POST', url: '/v1/auth/register', payload: {
    email: 'search@example.test', password: 'a-test-password', displayName: 'Al Owner',
  } });
  assert.equal(registration.statusCode, 201);
  const { accessToken, profile } = registration.json();
  const add = async (displayName, visibility = 'public') => {
    const { rows: [row] } = await pool.query(`INSERT INTO accounts (issuer, subject, display_name, visibility)
      VALUES ('search-test', $1, $2, $3) RETURNING profile_id AS "profileId", display_name AS "displayName"`,
    [randomUUID(), displayName, visibility]);
    return row;
  };
  const exact = [await add('Al'), await add('al')];
  const alpha = await add('Alpha');
  const percent = await add('Al%One');
  const underscore = await add('Al_One');
  const backslash = await add('Al\\One');
  await add('Al Private', 'private');
  await add('Al Friends', 'friends');
  const blockedByMe = await add('Al Blocked');
  const blockedMe = await add('Al Blocking');
  await pool.query('INSERT INTO account_blocks (blocker_id, blocked_id) VALUES ($1, $2), ($3, $1)',
    [profile.profileId, blockedByMe.profileId, blockedMe.profileId]);
  const search = (name, authenticated = true) => app.inject({ method: 'GET',
    url: '/v1/me/friends/search?q=' + encodeURIComponent(name),
    headers: authenticated ? { authorization: `Bearer ${accessToken}` } : {},
  });
  assert.equal((await search('Al', false)).statusCode, 401);
  for (const invalid of ['', 'a', '  ', 'a'.repeat(65), 'Al\nX', 'Al\u202e'])
    assert.equal((await search(invalid)).statusCode, 400);
  const found = await search('  AL  ');
  assert.equal(found.statusCode, 200);
  assert.equal(found.headers['cache-control'], 'no-store');
  const { profiles, truncated } = found.json();
  assert.equal(truncated, false);
  assert.deepEqual(profiles.slice(0, 2), exact.sort((a, b) => a.profileId.localeCompare(b.profileId)));
  assert.deepEqual(new Set(profiles.map(({ profileId }) => profileId)),
    new Set([...exact, alpha, percent, underscore, backslash].map(({ profileId }) => profileId)));
  assert.deepEqual((await search('Al%')).json().profiles, [percent]);
  assert.deepEqual((await search('Al_')).json().profiles, [underscore]);
  assert.deepEqual((await search('Al\\')).json().profiles, [backslash]);
  assert.deepEqual((await search("Al' OR 1=1 --")).json(), { profiles: [], truncated: false });
  const cyrillic = await add('Игрок');
  assert.deepEqual((await search('игР')).json().profiles, [cyrillic]);
  const accented = await add('Café');
  assert.deepEqual((await search('Cafe\u0301')).json().profiles, [accented]);
  await pool.query(`INSERT INTO accounts (issuer, subject, display_name, visibility)
    SELECT 'many-search-test', n::text, 'Many ' || lpad(n::text, 2, '0'), 'public' FROM generate_series(1, 25) n`);
  const many = (await search('Many')).json();
  assert.equal(many.profiles.length, 20);
  assert.equal(many.truncated, true);
  assert.equal(many.profiles[0].displayName, 'Many 01');
  assert.equal(many.profiles[19].displayName, 'Many 20');
  const limited = await Promise.all(Array.from({ length: 31 }, () => search('Many')));
  assert.ok(limited.some(({ statusCode }) => statusCode === 429));
});
