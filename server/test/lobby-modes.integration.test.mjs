import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { migrateDatabase } from '../dist/database.js';
import { importLobbyModes } from '../dist/import-lobby-modes.js';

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
  for (const input of [null, [{ gameId, modes: ['unknown'] }], [{ gameId, modes: ['lan', 'lan'] }],
    [{ gameId, modes: [] }, { gameId: gameId.toUpperCase(), modes: [] }]])
    await assert.rejects(importLobbyModes(pool, input));
  await assert.rejects(importLobbyModes(pool, [{ gameId, modes: [] }, { gameId: mergedId, modes: ['lan'] }]));
  assert.deepEqual(await modes(), ['lan', 'online_coop']);
  await importLobbyModes(pool, [{ gameId, modes: ['local_coop'] }]);
  assert.deepEqual(await modes(), ['local_coop']);
  await importLobbyModes(pool, [{ gameId, modes: [] }]);
  assert.deepEqual(await modes(), []);
});
