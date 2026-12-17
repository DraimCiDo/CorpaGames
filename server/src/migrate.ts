import { createPool, migrateDatabase } from './database.js';

const pool = createPool(process.env.DATABASE_URL);
try {
  await migrateDatabase(pool);
  console.log('Database migrations are up to date');
} finally {
  await pool.end();
}
