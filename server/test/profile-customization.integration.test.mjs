import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import sharp from 'sharp';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;
test('profile appearance sanitizes images, persists edits and respects visibility, friends and export', {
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
  const request = (method, url, payload, token) => app.inject({ method, url, payload,
    headers: token ? { authorization: `Bearer ${token}` } : {} });
  const register = async name => {
    const response = await request('POST', '/v1/auth/register', { email: `${name}@example.test`, password: 'a-test-password', displayName: name });
    assert.equal(response.statusCode, 201);
    return response.json();
  };
  const alice = await register('Alice'), bob = await register('Bob'), stranger = await register('Stranger');
  const path = '/v1/me/profile-customization';
  const profilePath = '/v1/profiles/' + alice.profile.profileId;
  assert.equal((await request('GET', path)).statusCode, 401);
  const initial = (await request('GET', path, undefined, alice.accessToken)).json();
  assert.deepEqual(initial, { summary: '', theme: 'midnight', favoriteGenres: [], showFriends: false, avatar: null, cover: null });
  const source = await sharp({ create: { width: 64, height: 48, channels: 3, background: '#aabbcc' } })
    .withMetadata().png().toBuffer();
  const draft = { summary: '  Привет!\n<script>alert(1)</script>  ', theme: 'violet', favoriteGenres: ['rpg', 'strategy'],
    showFriends: true, avatarUpload: source.toString('base64'), coverUpload: source.toString('base64') };
  assert.equal((await request('PUT', path, draft)).statusCode, 401);
  const saved = await request('PUT', path, draft, alice.accessToken);
  assert.equal(saved.statusCode, 200);
  assert.equal(saved.headers['cache-control'], 'no-store');
  const style = saved.json();
  assert.equal(style.summary, draft.summary.trim());
  for (const [key, width, height] of [['avatar', 256, 256], ['cover', 1280, 320]]) {
    assert.match(style[key], /^data:image\/webp;base64,/);
    const meta = await sharp(Buffer.from(style[key].split(',')[1], 'base64')).metadata();
    assert.equal(meta.width, width); assert.equal(meta.height, height);
    assert.equal(meta.format, 'webp'); assert.equal(meta.exif, undefined); assert.equal(meta.icc, undefined);
  }
  assert.equal((await request('GET', path, undefined, bob.accessToken)).json().avatar, null);
  assert.deepEqual((await request('GET', profilePath)).json().customization, style);
  const relationships = (await request('GET', profilePath, undefined, bob.accessToken)).json();
  assert.equal(relationships.relationship.relation, 'none');
  await request('POST', '/v1/me/friends/' + alice.profile.profileId, { action: 'request' }, bob.accessToken);
  const incoming = (await request('GET', '/v1/me/friends', undefined, alice.accessToken)).json().contacts[0];
  await request('POST', '/v1/me/friends/' + bob.profile.profileId,
    { action: 'accept', relationshipId: incoming.relationshipId }, alice.accessToken);
  const publicProfile = (await request('GET', profilePath)).json();
  assert.deepEqual(publicProfile.social, { friendCount: 1, friends: [{ profileId: bob.profile.profileId, displayName: 'Bob' }] });
  assert.equal((await request('GET', profilePath, undefined, bob.accessToken)).json().relationship.relation, 'friend');
  await request('PATCH', '/v1/me/profile', { visibility: 'private' }, bob.accessToken);
  assert.deepEqual((await request('GET', profilePath)).json().social.friends, []);
  const edit = { summary: 'Изменено', theme: 'emerald', favoriteGenres: ['sandbox'], showFriends: false };
  assert.equal((await request('PUT', path, edit, alice.accessToken)).statusCode, 200);
  assert.equal((await request('GET', path, undefined, alice.accessToken)).json().avatar, style.avatar);
  assert.equal((await request('GET', profilePath)).json().social, undefined);
  for (const invalid of [
    { ...edit, favoriteGenres: ['rpg', 'rpg'] }, { ...edit, theme: 'unknown' }, { ...edit, summary: 'x'.repeat(501) },
    { ...edit, avatarUpload: Buffer.from('<svg></svg>').toString('base64') }, { ...edit, avatarUpload: 'not_base64' },
    { ...edit, coverUpload: Buffer.alloc(2 * 1024 * 1024 + 1).toString('base64') },
    { ...edit, summary: 'bad\u0000text' },
  ]) assert.equal((await request('PUT', path, invalid, alice.accessToken)).statusCode, 400);
  assert.equal((await request('GET', path, undefined, alice.accessToken)).json().summary, 'Изменено');
  const exported = await request('GET', '/v1/me/export', undefined, alice.accessToken);
  assert.equal(exported.statusCode, 200);
  assert.equal(exported.body.trim().split('\n').map(line => JSON.parse(line)).find(row => row.kind === 'profile_customization').data.avatar, style.avatar);
  await request('PATCH', '/v1/me/profile', { visibility: 'friends' }, alice.accessToken);
  assert.equal((await request('GET', profilePath)).statusCode, 404);
  assert.equal((await request('GET', profilePath, undefined, stranger.accessToken)).statusCode, 404);
  assert.equal((await request('GET', profilePath, undefined, bob.accessToken)).statusCode, 200);
  await request('POST', '/v1/me/friends/' + bob.profile.profileId, { action: 'block' }, alice.accessToken);
  assert.equal((await request('GET', profilePath, undefined, bob.accessToken)).statusCode, 404);
  await request('PATCH', '/v1/me/profile', { visibility: 'private' }, alice.accessToken);
  assert.equal((await request('GET', profilePath, undefined, alice.accessToken)).statusCode, 200);
  assert.equal((await request('PUT', path, { ...edit, avatarUpload: null, coverUpload: null }, alice.accessToken)).statusCode, 200);
  const cleared = (await request('GET', path, undefined, alice.accessToken)).json();
  assert.equal(cleared.avatar, null); assert.equal(cleared.cover, null);
  await pool.query('DELETE FROM accounts WHERE profile_id = $1', [alice.profile.profileId]);
  assert.equal((await pool.query('SELECT count(*)::int AS total FROM profile_customizations')).rows[0].total, 0);
});
