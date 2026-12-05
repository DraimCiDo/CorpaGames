import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { maxSaveBytes, prepareSave } from '../dist/cloud-save-manifest.js';
import { configuredSaveStorage } from '../dist/cloud-save-storage.js';
import { collectCloudSaveObjects, saveQuota } from '../dist/cloud-saves.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';

const connectionString = process.env.TEST_DATABASE_URL;
const digest = bytes => createHash('sha256').update(bytes).digest('hex');
const file = (path, contents) => {
  const bytes = Buffer.from(contents);
  return { path, size: bytes.length, sha256: digest(bytes), data: bytes.toString('base64') };
};

test('cloud save manifests reject paths that are ambiguous or unsafe to restore', () => {
  for (const path of ['../slot', '/absolute', 'slot//file', 'C:/save', 'D\\slot', 'save:stream', 'saves/NUL.txt',
    'games/COM².ini', '.hidden/..', 'filename. ', 'not\u0000allowed', 'Cafe\u0301.dat']) {
    assert.equal(prepareSave([file(path, 'x')]), null, JSON.stringify(path));
  }
  for (const names of [['a', 'A'], ['slot', 'Slot/file'], ['slot/file', 'Slot'], ['slot/one', 'Slot/two']]) {
    assert.equal(prepareSave(names.map(path => file(path, 'x'))), null, JSON.stringify(names));
  }
  const bytes = file('slot.data', 'X');
  assert.equal(prepareSave([{ ...bytes, data: 'WB==' }]), null);
  assert.equal(prepareSave([{ ...bytes, sha256: '0'.repeat(64) }]), null);
  assert.equal(prepareSave([{ ...bytes, size: maxSaveBytes + 1 }]), null);
  assert.deepEqual(prepareSave([file('z/Слот.dat', 'last'), file('a/slot.dat', 'first')]).bytes,
    Buffer.from('firstlast'));
});

test('cloud saves retain conflicts, restore versions and isolate accounts on PostgreSQL', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const external = process.env.TEST_CLOUD_SAVE_S3 === '1' ? configuredSaveStorage(process.env) : null;
  if (process.env.TEST_CLOUD_SAVE_S3 === '1') assert.ok(external, 'Configure the S3 test bucket');
  const memory = new Map();
  const staged = new Set();
  const removed = new Set();
  let failUpload = false;
  const store = {
    async put(id, bytes) {
      staged.add(id);
      if (external) await external.put(id, bytes);
      else memory.set(id, Buffer.from(bytes));
      if (failUpload) throw new Error('Storage write acknowledgement lost');
    },
    async download(id) {
      return external ? external.download(id) : 'https://storage.example/' + id;
    },
    async remove(id) {
      if (external) await external.remove(id);
      else memory.delete(id);
      removed.add(id);
    },
  };
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null,
    nativeAuthPool: pool, accounts: { pool, authenticate: createNativeAuthenticator(pool) }, saveStorage: store,
  });
  context.after(async () => {
    await app.close();
    if (external) await Promise.all([...staged].filter(id => !removed.has(id)).map(id => external.remove(id)));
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
    return response.json().accessToken;
  };
  const alice = await register('Alice');
  const bob = await register('Bob');
  const { rows: [{ id: gameId }] } = await pool.query("INSERT INTO catalog_games (title) VALUES ('Fixture game') RETURNING id");
  const path = `/v1/me/saves/${gameId}/portable-v1`;
  const version = id => `${path}/versions/${id}`;
  const history = async (token = alice) => {
    const response = await request('GET', path, undefined, token);
    assert.equal(response.statusCode, 200, response.body);
    assert.equal(response.headers['cache-control'], 'no-store');
    return response.json();
  };
  const empty = { generation: null, head: null, versions: [], quota: saveQuota };
  assert.deepEqual(await history(), empty);
  assert.equal((await request('GET', path)).statusCode, 401);
  const root = { generation: null, baseRevision: null, device: 'Desktop', files: [file('slot/a.dat', 'original')] };
  const first = randomUUID();
  const rejected = await request('PUT', version(first), { ...root, files: [file('../outside', 'x')] }, alice);
  assert.equal(rejected.statusCode, 400, rejected.body);
  assert.equal(staged.size, 0);
  assert.equal((await request('PUT', version(first), { ...root, baseRevision: randomUUID() }, alice)).statusCode, 409);

  failUpload = true;
  const failed = await request('PUT', version(first), root, alice);
  assert.equal(failed.statusCode, 503, failed.body);
  assert.deepEqual(await history(), empty);
  const orphan = [...staged][0];
  failUpload = false;
  const initial = await request('PUT', version(first), root, alice);
  assert.equal(initial.statusCode, 200, initial.body);
  assert.equal((await request('PUT', version(first), root, alice)).json().revision.id, first);
  assert.equal((await request('PUT', version(first), { ...root, device: 'Different' }, alice)).json().status, 'revision_id_in_use');
  assert.equal(staged.size, 2);

  const uploads = [
    { id: randomUUID(), upload: { ...root, baseRevision: first, files: [file('slot/a.dat', 'desktop')] } },
    { id: randomUUID(), upload: { ...root, baseRevision: first, device: 'Deck', files: [file('slot/a.dat', 'deck')] } },
  ];
  const responses = await Promise.all(uploads.map(item => request('PUT', version(item.id), item.upload, alice)));
  assert.deepEqual(responses.map(item => item.statusCode).sort(), [200, 409], responses.map(item => item.body).join('\n'));
  const current = responses.find(item => item.statusCode === 200).json().revision.id;
  const losing = uploads.find(item => item.id !== current);
  assert.deepEqual(new Set((await history()).versions.map(({ id }) => id)), new Set([first, ...uploads.map(item => item.id)]));
  assert.equal((await history()).head, current);
  assert.equal((await request('PUT', version(losing.id), losing.upload, alice)).json().status, 'conflict_saved');
  assert.deepEqual(await history(bob), empty);
  assert.equal((await request('GET', version(losing.id), undefined, bob)).statusCode, 404);
  assert.equal((await request('DELETE', version(losing.id), undefined, bob)).statusCode, 404);

  const read = await request('GET', version(losing.id), undefined, alice);
  assert.equal(read.statusCode, 200, read.body);
  const { data, ...expectedManifest } = losing.upload.files[0];
  const { downloadUrl, manifest, expiresInSeconds } = read.json();
  assert.deepEqual(manifest, [expectedManifest]);
  assert.equal(expiresInSeconds, 120);
  if (external) {
    const download = await fetch(downloadUrl);
    assert.equal(download.status, 200);
    assert.equal(digest(Buffer.from(await download.arrayBuffer())), expectedManifest.sha256);
  } else {
    assert.equal(memory.get(new URL(downloadUrl).pathname.slice(1)).toString('base64'), data);
  }

  const restored = randomUUID();
  const restorePath = `${path}/restores/${restored}`;
  const restore = { generation: null, baseRevision: current, sourceRevision: losing.id, device: 'Deck' };
  assert.equal((await request('PUT', restorePath, { ...restore, baseRevision: first }, alice)).json().status, 'head_changed');
  assert.equal((await request('PUT', restorePath, restore, alice)).json().head, restored);
  assert.equal((await request('PUT', restorePath, restore, alice)).json().head, restored);
  assert.equal((await request('DELETE', version(restored), undefined, alice)).statusCode, 409);
  assert.equal((await request('DELETE', version(losing.id), undefined, alice)).statusCode, 200);
  assert.equal((await request('GET', version(losing.id), undefined, alice)).statusCode, 404);
  assert.equal((await request('PUT', version(losing.id), losing.upload, alice)).json().status, 'version_deleted');

  for (let count = 3; count < saveQuota.slotVersions; count++) {
    const next = await request('PUT', version(randomUUID()), root, alice);
    assert.equal(next.statusCode, 409, next.body);
    assert.equal(next.json().status, 'conflict_saved');
  }
  const overflow = randomUUID();
  assert.equal((await request('PUT', version(overflow), root, alice)).statusCode, 413);
  assert.equal((await history()).head, restored);
  assert.equal((await request('DELETE', version(first), undefined, alice)).statusCode, 200);
  assert.equal((await request('PUT', version(overflow), root, alice)).json().status, 'conflict_saved');

  await pool.query("UPDATE cloud_save_objects SET cleanup_after = now() WHERE cleanup_after IS NOT NULL");
  await collectCloudSaveObjects(pool, store);
  assert.ok(removed.has(orphan));
  assert.equal((await request('GET', version(restored), undefined, alice)).statusCode, 200);
  const clear = { generation: null, baseRevision: restored, requestId: randomUUID() };
  assert.equal((await request('POST', `${path}/clear`, { ...clear, baseRevision: current }, alice)).statusCode, 409);
  const cleared = await request('POST', `${path}/clear`, clear, alice);
  assert.equal(cleared.statusCode, 200, cleared.body);
  const generation = cleared.json().generation;
  assert.ok(generation);
  assert.deepEqual(await history(), { ...empty, generation });
  assert.equal((await request('PUT', version(first), root, alice)).json().status, 'generation_changed');
  const replacement = randomUUID();
  assert.equal((await request('PUT', version(replacement), { ...root, generation }, alice)).statusCode, 200);
  const replacementDetails = await request('GET', version(replacement), undefined, alice);
  assert.equal(replacementDetails.statusCode, 200);
  assert.equal(replacementDetails.json().generation, generation);
  assert.equal((await request('POST', `${path}/clear`, clear, alice)).json().head, replacement);
  assert.equal((await history()).head, replacement);
  await pool.query('DELETE FROM accounts');
  await pool.query("UPDATE cloud_save_objects SET cleanup_after = now() WHERE cleanup_after IS NOT NULL");
  await collectCloudSaveObjects(pool, store);
  assert.ok([...staged].every(id => removed.has(id)));
});
