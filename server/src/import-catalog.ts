import { readFile } from 'node:fs/promises';
import { applyCatalogMappings } from './catalog.js';
import { createPool } from './database.js';

const path = process.argv[2];
if (!path || process.argv.length !== 3) {
  throw new Error('Usage: npm run catalog:import -- <mappings.json>');
}

const mappings: unknown = JSON.parse(await readFile(path, 'utf8'));
const pool = createPool(process.env.DATABASE_URL);
try {
  await applyCatalogMappings(pool, mappings);
  console.log('Catalog mappings committed');
} finally {
  await pool.end();
}
