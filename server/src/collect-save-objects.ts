import { configuredSaveStorage } from './cloud-save-storage.js';
import { collectCloudSaveObjects } from './cloud-saves.js';
import { createPool } from './database.js';

try {
  const storage = configuredSaveStorage(process.env);
  if (!storage) throw new Error('Cloud save storage is required');
  const pool = createPool(process.env.DATABASE_URL);
  try {
    const deleted = await collectCloudSaveObjects(pool, storage);
    console.log(JSON.stringify({ deleted }));
  } finally {
    await pool.end();
  }
} catch {
  console.error('Cloud save cleanup failed. Verify the database and storage configuration.');
  process.exitCode = 1;
}
