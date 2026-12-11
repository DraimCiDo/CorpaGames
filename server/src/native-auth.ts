import { createHash, randomBytes, randomUUID, scrypt, timingSafeEqual } from 'node:crypto';
import type { Pool, PoolClient } from 'pg';
import type { AccountProfile } from './accounts.js';
import type { AccountAuthenticator } from './oidc.js';

const nativeIssuer = 'corpagames:local';
const sessionSeconds = 86400;
const profileFields = 'id, profile_id AS "profileId", display_name AS "displayName", visibility';
type AccountRow = AccountProfile & { id: string };
type Database = Pool | PoolClient;

export function derivePassword(password: string, salt: Buffer) {
  return new Promise<Buffer>((resolve, reject) => {
    scrypt(password, salt, 32, { N: 32768, r: 8, p: 3, maxmem: 64 * 1024 * 1024 }, (error, key) => {
      if (error) reject(error);
      else resolve(key);
    });
  });
}

function hashToken(token: string) {
  return createHash('sha256').update(token).digest();
}

export function nativeSessionHash(header: string | undefined) {
  const token = /^Bearer (cg_[A-Za-z0-9_-]{43})$/i.exec(header ?? '')?.[1];
  return token ? hashToken(token) : null;
}

async function issueSession(db: Database, account: AccountRow, deviceName = 'CorpaGames') {
  const accessToken = `cg_${randomBytes(32).toString('base64url')}`;
  await db.query(`INSERT INTO account_sessions (token_hash, account_id, expires_at, device_name)
    VALUES ($1, $2, now() + $3 * interval '1 second', $4)`, [hashToken(accessToken), account.id, sessionSeconds, deviceName]);
  const { profileId, displayName, visibility } = account;
  const { rows: [credential] } = await db.query<{ verified: boolean }>(
    'SELECT email_verified AS verified FROM account_credentials WHERE account_id = $1', [account.id]);
  return { accessToken, emailVerified: Boolean(credential?.verified), expiresIn: sessionSeconds, profile: { profileId, displayName, visibility } };
}

export async function registerNativeAccount(pool: Pool, email: string, password: string, name: string | null, deviceName = 'CorpaGames') {
  const salt = randomBytes(16);
  const key = await derivePassword(password, salt);
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const { rows } = await client.query<AccountRow>(`INSERT INTO accounts (issuer, subject, display_name)
      VALUES ($1, $2, $3) RETURNING ${profileFields}`, [nativeIssuer, randomUUID(), name]);
    await client.query(`INSERT INTO account_credentials (account_id, email, password_salt, password_hash)
      VALUES ($1, $2, $3, $4)`, [rows[0].id, email, salt, key]);
    const reply = await issueSession(client, rows[0], deviceName);
    await client.query('COMMIT');
    return reply;
  } catch (error) {
    await client.query('ROLLBACK');
    if (typeof error === 'object' && error && 'constraint' in error && error.constraint === 'account_credentials_email_key')
      return null;
    throw error;
  } finally {
    client.release();
  }
}

export async function signInNativeAccount(pool: Pool, email: string, password: string, deviceName = 'CorpaGames') {
  const { rows } = await pool.query<AccountRow & { password_salt: Buffer; password_hash: Buffer }>(`
    SELECT ${profileFields}, password_salt, password_hash
    FROM account_credentials JOIN accounts ON accounts.id = account_credentials.account_id WHERE email = $1`, [email]);
  const account = rows[0];
  const key = await derivePassword(password, account?.password_salt ?? Buffer.alloc(16));
  if (!timingSafeEqual(account?.password_hash ?? Buffer.alloc(32), key) || !account) return null;
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query('SELECT id FROM accounts WHERE id = $1 FOR UPDATE', [account.id]);
    const current = await client.query<{ password_hash: Buffer }>(
      'SELECT password_hash FROM account_credentials WHERE account_id = $1', [account.id]);
    // A reset may have committed while scrypt ran. The old password cannot issue a new session.
    if (!current.rows[0] || !timingSafeEqual(current.rows[0].password_hash, account.password_hash)) {
      await client.query('COMMIT'); return null;
    }
    await client.query('DELETE FROM account_sessions WHERE account_id = $1 AND expires_at <= now()', [account.id]);
    const session = await issueSession(client, account, deviceName);
    await client.query('COMMIT');
    return session;
  } catch (error) { await client.query('ROLLBACK'); throw error; }
  finally { client.release(); }
}

export function createNativeAuthenticator(pool: Pool, fallback?: AccountAuthenticator): AccountAuthenticator {
  return async (header) => {
    const digest = nativeSessionHash(header);
    if (!digest) return fallback ? fallback(header) : null;
    const { rows } = await pool.query<{ subject: string }>(`SELECT accounts.subject
      FROM account_sessions JOIN accounts ON accounts.id = account_sessions.account_id
      WHERE token_hash = $1 AND expires_at > now()`, [digest]);
    if (rows[0]) await pool.query(`UPDATE account_sessions SET last_used_at = clock_timestamp()
      WHERE token_hash = $1 AND last_used_at < clock_timestamp() - interval '5 minutes'`, [digest]);
    return rows[0] ? { issuer: nativeIssuer, subject: rows[0].subject, scopes: ['profile', 'downloads:write'] } : null;
  };
}

export async function revokeNativeSession(pool: Pool, header: string | undefined) {
  const digest = nativeSessionHash(header);
  if (!digest) return false;
  await pool.query('DELETE FROM account_sessions WHERE token_hash = $1', [digest]);
  return true;
}

export async function listNativeSessions(pool: Pool, header: string | undefined) {
  const digest = nativeSessionHash(header);
  if (!digest) return null;
  const { rows } = await pool.query(`SELECT session.id, session.device_name AS "deviceName",
      session.created_at AS "createdAt", session.last_used_at AS "lastUsedAt",
      session.expires_at AS "expiresAt", session.token_hash = $1 AS current
    FROM account_sessions AS session
    JOIN account_sessions AS caller ON caller.account_id = session.account_id
    WHERE caller.token_hash = $1 AND caller.expires_at > clock_timestamp()
      AND session.expires_at > clock_timestamp()
    ORDER BY session.created_at DESC, session.id`, [digest]);
  // Distinguish an expired caller from a valid account with one or more sessions.
  return rows.length ? { sessions: rows } : null;
}

export async function revokeNativeDevice(pool: Pool, header: string | undefined, sessionId?: string) {
  const digest = nativeSessionHash(header);
  if (!digest) return false;
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // Lock the account to serialize device actions from concurrent sessions.
    const caller = await client.query(`SELECT account.id FROM accounts AS account
      JOIN account_sessions AS session ON session.account_id = account.id
      WHERE session.token_hash = $1 AND session.expires_at > clock_timestamp() FOR UPDATE OF account`, [digest]);
    if (!caller.rowCount) { await client.query('COMMIT'); return false; }
    await client.query(`DELETE FROM account_sessions WHERE account_id = $1
      AND (($2::uuid IS NOT NULL AND id = $2) OR ($2::uuid IS NULL AND token_hash <> $3))`,
    [caller.rows[0].id, sessionId ?? null, digest]);
    await client.query('COMMIT');
    return true;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally { client.release(); }
}
