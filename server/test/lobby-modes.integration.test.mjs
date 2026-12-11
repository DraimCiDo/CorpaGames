import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { migrateDatabase } from '../dist/database.js';
import { importLobbyCompatibility, readLobbyCompatibility } from '../dist/lobby-compatibility.js';
import { importLobbyModes } from '../dist/import-lobby-modes.js';
import { validLobbyDeclarations } from '../dist/lobby-declarations.js';

const declaration = { mode: 'online_coop', edition: 'Standard', store: 'steam', platform: 'windows',
  publisher: 'Fixture publisher', crossplay: 'Steam and Epic on Windows',
  evidenceUrl: 'https://example.test/publisher/features#coop', recordedAt: '2026-01-01T00:00:00Z' };

test('publisher declarations validate their sources without accepting a tested integration status', () => {
  assert.equal(validLobbyDeclarations([declaration], ['online_coop']), true);
  for (const patch of [{ mode: 'unknown' }, { mode: 'lan' }, { store: 'unknown' }, { platform: 'unknown' },
    { publisher: '' }, { publisher: 'Hidden\u202e' }, { crossplay: true }, { evidenceUrl: 'http://example.test' },
    { evidenceUrl: 'https://user:password@example.test' }, { recordedAt: '2099-01-01T00:00:00Z' },
    { recordedAt: '2026-02-31T00:00:00Z' }, { recordedAt: undefined }, { status: 'automatic' }])
    assert.equal(validLobbyDeclarations([{ ...declaration, ...patch }], ['online_coop']), false, JSON.stringify(patch));
  assert.equal(validLobbyDeclarations([declaration, declaration], ['online_coop']), false);
  assert.equal(validLobbyDeclarations(Array(65).fill(declaration), ['online_coop']), false);
  assert.equal(validLobbyDeclarations(null, ['online_coop']), false);
});

const connectionString = process.env.TEST_DATABASE_URL;
test('lobby mode imports validate, replace and roll back atomically', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  context.after(async () => {
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });
  await migrateDatabase(pool);
  const gameId = randomUUID();
  const mergedId = randomUUID();
  await pool.query("INSERT INTO catalog_games (id, title) VALUES ($1, 'Game'), ($2, 'Merged')", [gameId, mergedId]);
  await pool.query('UPDATE catalog_games SET merged_into = $1 WHERE id = $2', [gameId, mergedId]);
  const initial = [{ gameId, modes: ['online_coop', 'lan'] }];
  await importLobbyModes(pool, initial);
  await importLobbyModes(pool, initial);
  const modes = async () => (await pool.query('SELECT mode FROM catalog_lobby_modes WHERE game_id = $1 ORDER BY mode', [gameId])).rows.map(row => row.mode);
  assert.deepEqual(await modes(), ['lan', 'online_coop']);
  const withDeclarations = [{ ...initial[0], declarations: [declaration, { ...declaration, mode: 'lan', crossplay: '' }] }];
  await importLobbyModes(pool, withDeclarations);
  await importLobbyModes(pool, withDeclarations);
  const published = async () => (await readLobbyCompatibility(pool, gameId)).declarations;
  assert.equal((await published()).length, 2);
  assert.equal((await published()).find(item => item.mode === 'online_coop').crossplay, declaration.crossplay);
  assert.equal((await published())[0].recordedAt.toISOString(), declaration.recordedAt.replace('Z', '.000Z'));
  assert.deepEqual((await readLobbyCompatibility(pool, gameId)).entries, []);
  await importLobbyModes(pool, initial);
  assert.equal((await published()).length, 2);
  await assert.rejects(importLobbyModes(pool, [
    { ...initial[0], declarations: [] }, { gameId: mergedId, modes: ['lan'] },
  ]));
  assert.equal((await published()).length, 2);
  await assert.rejects(importLobbyModes(pool, [{ ...initial[0], declarations: [declaration, declaration] }]));
  await importLobbyModes(pool, [{ ...initial[0], declarations: [] }]);
  assert.deepEqual(await published(), []);
  assert.deepEqual(await modes(), ['lan', 'online_coop']);
  await importLobbyModes(pool, withDeclarations);
  for (const input of [null, [{ gameId, modes: ['unknown'] }], [{ gameId, modes: ['lan', 'lan'] }],
    [{ gameId, modes: [] }, { gameId: gameId.toUpperCase(), modes: [] }]])
    await assert.rejects(importLobbyModes(pool, input));
  await assert.rejects(importLobbyModes(pool, [{ gameId, modes: [] }, { gameId: mergedId, modes: ['lan'] }]));
  assert.deepEqual(await modes(), ['lan', 'online_coop']);
  const record = { gameId, mode: 'online_coop', edition: 'Standard', store: 'steam', platform: 'linux',
    build: '1.0', runtime: 'Proton 9', status: 'manual', instructions: 'Use the game invitation menu.',
    evidenceUrl: 'https://example.test/publisher/multiplayer', testedAt: '2026-01-01T00:00:00Z',
    installations: [{ sourceId: 'fixture', entryId: 'game', version: '1.0', file: 'bin/game.exe', sha256: 'a'.repeat(64) }] };
  await importLobbyCompatibility(pool, [record]);
  await importLobbyCompatibility(pool, [record]);
  assert.equal((await readLobbyCompatibility(pool, gameId)).entries.length, 1);
  assert.deepEqual((await readLobbyCompatibility(pool, gameId)).entries[0].installations, record.installations);
  for (const patch of [{ file: '../escape' }, { file: '/absolute' }, { file: 'C:/game.exe' },
    { file: 'bin\\game.exe' }, { sha256: 'invalid' }])
    await assert.rejects(importLobbyCompatibility(pool, [{ ...record, installations: [{ ...record.installations[0], ...patch }] }]));
  for (const patch of [{ status: 'automatic' }, { evidenceUrl: 'http://example.test' }, { instructions: '' },
    { testedAt: undefined }, { platform: 'unknown' }])
    await assert.rejects(importLobbyCompatibility(pool, [{ ...record, ...patch }]));
  const unknownVersion = { ...record, installations: [{ ...record.installations[0], version: '' }] };
  await importLobbyCompatibility(pool, [unknownVersion]);
  assert.equal((await readLobbyCompatibility(pool, gameId)).entries[0].installations[0].version, '');
  await importLobbyCompatibility(pool, [record]);
  await assert.rejects(importLobbyCompatibility(pool, [record, record]));
  await assert.rejects(importLobbyCompatibility(pool, [{ ...record, instructions: 'Changed' },
    { ...record, mode: 'local_coop' }]));
  assert.equal((await readLobbyCompatibility(pool, gameId)).entries[0].instructions, record.instructions);
  await importLobbyCompatibility(pool, [{ ...record, status: 'incompatible', instructions: 'Offline build.' }]);
  assert.equal((await readLobbyCompatibility(pool, gameId)).entries[0].status, 'incompatible');
  const steam = { ...record, runtime: 'steam', adapter: 'steam_lobby', steamAppId: '730',
    installations: [{ ...record.installations[0], sourceId: 'steam-import', entryId: 'steam-import-730' }] };
  await importLobbyCompatibility(pool, [steam]);
  assert.equal((await readLobbyCompatibility(pool, gameId)).entries.find(entry => entry.adapter === 'steam_lobby').steamAppId, '730');
  for (const patch of [{ steamAppId: '4294967296' }, { runtime: 'native' }, { store: 'standalone' },
    { installations: [] }, { installations: 'invalid' }, { mode: 'lan' },
    { installations: [{ ...steam.installations[0], version: '' }] }])
    await assert.rejects(importLobbyCompatibility(pool, [{ ...steam, ...patch }]));
  await importLobbyModes(pool, [{ gameId, modes: ['local_coop'] }]);
  assert.deepEqual((await readLobbyCompatibility(pool, gameId)).entries, []);
  assert.deepEqual(await modes(), ['local_coop']);
  assert.deepEqual(await published(), []);
  await importLobbyModes(pool, [{ gameId, modes: [] }]);
  assert.deepEqual(await modes(), []);
});
