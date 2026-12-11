import { createHash } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import pg from 'pg';
import type { Pool } from 'pg';

const migrationFiles = ['001-catalog.sql', '002-catalog-redirects.sql', '003-download-completions.sql', '004-accounts.sql', '005-native-auth.sql', '006-play-time.sql', '007-profile-activity.sql', '008-friends.sql', '009-direct-messages.sql', '010-chat-moderation.sql', '011-profile-reports.sql', '012-contact-transfer.sql', '013-platform-metrics.sql', '014-local-achievements.sql', '015-achievement-wallet.sql', '016-cloud-saves.sql', '017-lobbies.sql', '018-lobby-invitations.sql', '019-lobby-messages.sql', '020-account-devices.sql', '021-account-recovery.sql', '022-account-retention.sql', '023-lobby-compatibility.sql', '024-lobby-installations.sql', '025-steam-lobby-connection.sql', '026-lobby-selected-setup.sql', '027-profile-name-search.sql', '028-profile-customization.sql', '029-lobby-declarations.sql'];
const migrationLock = 319240013;

export function createPool(connectionString: string | undefined) {
  if (!connectionString) throw new Error('DATABASE_URL is required');
  return new pg.Pool({ connectionString, connectionTimeoutMillis: 2_000, statement_timeout: 5_000 });
}

export async function migrateDatabase(pool: Pool) {
  const migrations = await Promise.all(migrationFiles.map(async (name) => {
    const sql = (await readFile(new URL(`../migrations/${name}`, import.meta.url), 'utf8')).replaceAll('\r\n', '\n');
    return { name, sql, checksum: createHash('sha256').update(sql).digest('hex') };
  }));
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query('SELECT pg_advisory_xact_lock($1)', [migrationLock]);
    await client.query(`CREATE TABLE IF NOT EXISTS platform_migrations (
      name text PRIMARY KEY,
      checksum text NOT NULL
    )`);
    const { rows } = await client.query<{ name: string; checksum: string }>(
      'SELECT name, checksum FROM platform_migrations ORDER BY name',
    );
    if (rows.some((row, index) => row.name !== migrations[index]?.name || row.checksum !== migrations[index].checksum)) {
      throw new Error('Database migration history does not match this version');
    }
    for (const migration of migrations.slice(rows.length)) {
      await client.query(migration.sql);
      await client.query('INSERT INTO platform_migrations (name, checksum) VALUES ($1, $2)', [migration.name, migration.checksum]);
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

export async function checkDatabase(pool: Pool) {
  const { rows } = await pool.query<{ name: string }>('SELECT name FROM platform_migrations ORDER BY name');
  if (rows.length !== migrationFiles.length || rows.some((row, index) => row.name !== migrationFiles[index])) {
    throw new Error('Database migrations are required');
  }
}
