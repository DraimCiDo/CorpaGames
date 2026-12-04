import pg from 'pg';
import { buildApp } from './app.js';

function readPort(value: string | undefined) {
  const port = Number(value ?? '3000');
  if (!Number.isInteger(port) || port < 1 || port > 65_535) {
    throw new Error('PORT must be an integer between 1 and 65535');
  }
  return port;
}

const connectionString = process.env.DATABASE_URL;
if (!connectionString) {
  throw new Error('DATABASE_URL is required');
}

const env = { host: process.env.HOST ?? '127.0.0.1', port: readPort(process.env.PORT) };
const pool = new pg.Pool({ connectionString, connectionTimeoutMillis: 2_000, query_timeout: 2_000 });
const app = await buildApp({
  logger: { redact: ['req.headers.authorization', 'req.headers.cookie'] },
  checkDatabase: async () => { await pool.query('SELECT 1'); },
});

pool.on('error', () => app.log.error('Idle database connection failed'));
app.addHook('onClose', async () => { await pool.end(); });

async function shutdown() {
  try {
    await app.close();
  } catch {
    app.log.error('API shutdown failed');
    process.exitCode = 1;
  }
}

process.once('SIGINT', shutdown);
process.once('SIGTERM', shutdown);

try {
  await app.listen(env);
} catch (error) {
  app.log.error(error, 'API startup failed');
  await shutdown();
  process.exitCode = 1;
}
