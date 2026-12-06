import { readFile } from 'node:fs/promises';
import { pathToFileURL } from 'node:url';
import type { Pool } from 'pg';
import { createPool } from './database.js';
import { lobbyModes } from './lobbies.js';

type ModeEntry = { gameId: string; modes: string[] };

export async function importLobbyModes(pool: Pool, input: unknown) {
  const ids = new Set<string>();
  if (!Array.isArray(input) || !input.every((entry): entry is ModeEntry => {
    if (!entry || typeof entry !== 'object' || typeof entry.gameId !== 'string'
      || !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(entry.gameId)
      || !Array.isArray(entry.modes) || !entry.modes.every((mode: unknown) =>
        typeof mode === 'string' && lobbyModes.includes(mode as typeof lobbyModes[number]))
      || new Set(entry.modes).size !== entry.modes.length || ids.has(entry.gameId.toLowerCase())) return false;
    ids.add(entry.gameId.toLowerCase());
    return true;
  })) throw new Error('Expected unique gameId entries with supported, unique modes');

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    for (const entry of [...input].sort((a, b) => a.gameId.toLowerCase().localeCompare(b.gameId.toLowerCase()))) {
      const game = await client.query('SELECT id FROM catalog_games WHERE id = $1 AND merged_into IS NULL FOR UPDATE', [entry.gameId]);
      if (!game.rowCount) throw new Error('Lobby modes require an active canonical game ID');
      await client.query('DELETE FROM catalog_lobby_modes WHERE game_id = $1 AND NOT (mode = ANY($2::text[]))', [entry.gameId, entry.modes]);
      for (const mode of entry.modes)
        await client.query('INSERT INTO catalog_lobby_modes (game_id, mode) VALUES ($1, $2) ON CONFLICT DO NOTHING', [entry.gameId, mode]);
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  if (process.argv.length !== 3) throw new Error('Usage: npm run lobbies:import -- <modes.json>');
  const input: unknown = JSON.parse(await readFile(process.argv[2], 'utf8'));
  const pool = createPool(process.env.DATABASE_URL);
  try {
    await importLobbyModes(pool, input);
    console.log('Lobby modes committed');
  } finally {
    await pool.end();
  }
}
