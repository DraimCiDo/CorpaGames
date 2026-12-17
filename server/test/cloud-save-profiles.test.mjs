import assert from 'node:assert/strict';
import { generateKeyPairSync, sign } from 'node:crypto';
import { mkdtemp, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';
import { buildApp } from '../dist/app.js';
import { configuredSaveProfileCatalog } from '../dist/cloud-save-profiles.js';

test('cloud save profile catalog serves only bounded data signed by the configured key', async context => {
  const directory = await mkdtemp(join(tmpdir(), 'cg-save-profiles-'));
  const path = join(directory, 'profiles.json');
  const { publicKey, privateKey } = generateKeyPairSync('ed25519');
  const key = publicKey.export({ format: 'jwk' }).x;
  assert.equal(configuredSaveProfileCatalog({}), undefined);
  assert.throws(() => configuredSaveProfileCatalog({ CLOUD_SAVE_PROFILES_FILE: path }));
  const lookup = configuredSaveProfileCatalog({ CLOUD_SAVE_PROFILES_FILE: path, CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY: key });
  const app = await buildApp({
    checkDatabase: async () => {}, resolveGame: async () => null, resolveGameById: async () => null, saveProfiles: lookup,
  });
  context.after(async () => { await app.close(); await rm(directory, { recursive: true, force: true }); });
  const get = () => app.inject({ url: '/v1/saves/profiles' });
  assert.equal((await get()).statusCode, 503);
  const payload = Buffer.from(JSON.stringify({ schemaVersion: 1, profiles: [{ gameId: 'fixture' }] }));
  const envelope = { payload: payload.toString('base64url'), signature: sign(null, payload, privateKey).toString('base64url') };
  await writeFile(path, JSON.stringify(envelope));
  const result = await get();
  assert.equal(result.statusCode, 200);
  assert.equal(result.headers['cache-control'], 'no-store');
  assert.deepEqual(result.json(), envelope);
  const { privateKey: different } = generateKeyPairSync('ed25519');
  await writeFile(path, JSON.stringify({ ...envelope, signature: sign(null, payload, different).toString('base64url') }));
  assert.equal((await get()).statusCode, 503);
  await writeFile(path, JSON.stringify({ ...envelope, payload: envelope.payload + '=' }));
  assert.equal((await get()).statusCode, 503);
  const unsupported = Buffer.from(JSON.stringify({ schemaVersion: 2, profiles: [{}] }));
  await writeFile(path, JSON.stringify({ payload: unsupported.toString('base64url'),
    signature: sign(null, unsupported, privateKey).toString('base64url') }));
  assert.equal((await get()).statusCode, 503);
  const empty = Buffer.from(JSON.stringify({ schemaVersion: 1, profiles: [] }));
  const emptyEnvelope = { payload: empty.toString('base64url'), signature: sign(null, empty, privateKey).toString('base64url') };
  await writeFile(path, JSON.stringify(emptyEnvelope));
  assert.deepEqual((await get()).json(), emptyEnvelope);
  const missing = Buffer.from(JSON.stringify({ schemaVersion: 1 }));
  await writeFile(path, JSON.stringify({ payload: missing.toString('base64url'),
    signature: sign(null, missing, privateKey).toString('base64url') }));
  assert.equal((await get()).statusCode, 503);
  await writeFile(path, 'x'.repeat(256 * 1024 + 1));
  assert.equal((await get()).statusCode, 503);
  await writeFile(path, JSON.stringify(envelope));
  assert.equal((await get()).statusCode, 200);
});
