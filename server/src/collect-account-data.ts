import { parseArgs } from 'node:util';
import { collectAccountData, configuredRetentionPolicy } from './account-retention.js';
import { checkDatabase, createPool } from './database.js';

try {
  const { values } = parseArgs({ options: { apply: { type: 'boolean', default: false }, 'batch-size': { type: 'string', default: '500' } } });
  if (!/^[1-9][0-9]{0,3}$/.test(values['batch-size'])) throw new Error('Invalid batch size');
  const policy = configuredRetentionPolicy(process.env);
  const pool = createPool(process.env.DATABASE_URL);
  try {
    await checkDatabase(pool);
    const result = await collectAccountData(pool, { apply: values.apply, batchSize: Number(values['batch-size']), policy });
    console.log(JSON.stringify(result));
  } finally { await pool.end(); }
} catch {
  console.error('Account cleanup failed. Check options, migrations and database configuration.');
  process.exitCode = 1;
}
