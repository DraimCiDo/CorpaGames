import { readFile } from 'node:fs/promises';
import { createPool } from './database.js';
import { importLobbyCompatibility } from './lobby-compatibility.js';

if (process.argv.length !== 3) throw new Error('Usage: npm run lobbies:compatibility -- <records.json>');
const input: unknown = JSON.parse(await readFile(process.argv[2], 'utf8'));
const pool = createPool(process.env.DATABASE_URL);
try {
  await importLobbyCompatibility(pool, input);
  console.log('Lobby compatibility committed');
} finally { await pool.end(); }
