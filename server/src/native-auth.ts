import { createHash, randomBytes, randomUUID, scrypt, timingSafeEqual } from 'node:crypto';
import type { Pool, PoolClient } from 'pg';
import type { AccountProfile } from './accounts.js';
import type { AccountAuthenticator } from './oidc.js';

const nativeIssuer = 'corpagames:local';
const sessionSeconds = 86400;
const profileFields = 'id, profile_id AS "profileId", display_name AS "displayName", visibility';
type AccountRow = AccountProfile & { id: string };
type Database = Pool | PoolClient;

function derivePassword(password: string, salt: Buffer) {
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

async function issueSession(db: Database, account: AccountRow) {
  const accessToken = `cg_${randomBytes(32).toString('base64url')}`;
  await db.query(`INSERT INTO account_sessions (token_hash, account_id, expires_at)
    VALUES ($1, $2, now() + $3 * interval '1 second')`, [hashToken(accessToken), account.id, sessionSeconds]);
  const { profileId, displayName, visibility } = account;
  return { accessToken, expiresIn: sessionSeconds, profile: { profileId, displayName, visibility } };
}

export async function registerNativeAccount(pool: Pool, email: string, password: string, name: string | null) {
  const salt = randomBytes(16);
  const key = await derivePassword(password, salt);
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const { rows } = await client.query<AccountRow>(`INSERT INTO accounts (issuer, subject, display_name)
      VALUES ($1, $2, $3) RETURNING ${profileFields}`, [nativeIssuer, randomUUID(), name]);
    await client.query(`INSERT INTO account_credentials (account_id, email, password_salt, password_hash)
      VALUES ($1, $2, $3, $4)`, [rows[0].id, email, salt, key]);
    const reply = await issueSession(client, rows[0]);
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

export async function signInNativeAccount(pool: Pool, email: string, password: string) {
  const { rows } = await pool.query<AccountRow & { password_salt: Buffer; password_hash: Buffer }>(`
    SELECT ${profileFields}, password_salt, password_hash
    FROM account_credentials JOIN accounts ON accounts.id = account_credentials.account_id WHERE email = $1`, [email]);
  const account = rows[0];
  const key = await derivePassword(password, account?.password_salt ?? Buffer.alloc(16));
  if (!timingSafeEqual(account?.password_hash ?? Buffer.alloc(32), key) || !account) return null;
  await pool.query('DELETE FROM account_sessions WHERE account_id = $1 AND expires_at <= now()', [account.id]);
  return issueSession(pool, account);
}

export function createNativeAuthenticator(pool: Pool, fallback?: AccountAuthenticator): AccountAuthenticator {
  return async (header) => {
    const digest = nativeSessionHash(header);
    if (!digest) return fallback ? fallback(header) : null;
    const { rows } = await pool.query<{ subject: string }>(`SELECT accounts.subject
      FROM account_sessions JOIN accounts ON accounts.id = account_sessions.account_id
      WHERE token_hash = $1 AND expires_at > now()`, [digest]);
    return rows[0] ? { issuer: nativeIssuer, subject: rows[0].subject, scopes: ['profile', 'downloads:write'] } : null;
  };
}

export async function revokeNativeSession(pool: Pool, header: string | undefined) {
  const digest = nativeSessionHash(header);
  if (!digest) return false;
  await pool.query('DELETE FROM account_sessions WHERE token_hash = $1', [digest]);
  return true;
}
