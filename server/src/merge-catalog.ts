import { mergeCatalogGames } from './catalog.js';
import { createPool } from './database.js';

const [, , sourceId, targetId] = process.argv;
if (!sourceId || !targetId || process.argv.length !== 4) {
  throw new Error('Usage: npm run catalog:merge -- <source-id> <target-id>');
}

const pool = createPool(process.env.DATABASE_URL);
try {
  await mergeCatalogGames(pool, sourceId, targetId);
  console.log('Catalog games merged');
} finally {
  await pool.end();
}
