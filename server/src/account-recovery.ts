import { createHash, randomBytes } from 'node:crypto';
import type { Pool } from 'pg';
import { derivePassword, nativeSessionHash } from './native-auth.js';
import type { SendAccountEmail } from './account-email.js';

type Purpose = 'verify' | 'reset';
const digest = (code: string) => createHash('sha256').update(code).digest();
const validCode = (code: string) => /^ce_[A-Za-z0-9_-]{43}$/.test(code);

export async function nativeEmailAccount(pool: Pool, header: string | undefined) {
  const hash = nativeSessionHash(header);
  if (!hash) return null;
  const { rows } = await pool.query<{ id: string; email: string; emailVerified: boolean }>(`
    SELECT credential.account_id AS id, credential.email, credential.email_verified AS "emailVerified"
    FROM account_credentials AS credential JOIN account_sessions AS session USING (account_id)
    WHERE session.token_hash = $1 AND session.expires_at > clock_timestamp()`, [hash]);
  return rows[0] ?? null;
}

export async function requestAccountEmail(pool: Pool, accountId: string, purpose: Purpose, send: SendAccountEmail) {
  const client = await pool.connect();
  const code = `ce_${randomBytes(32).toString('base64url')}`;
  let recipient: string | undefined;
  try {
    await client.query('BEGIN');
    await client.query('SELECT id FROM accounts WHERE id = $1 FOR UPDATE', [accountId]);
    const { rows: [account] } = await client.query<{ email: string; verified: boolean }>(
      'SELECT email, email_verified AS verified FROM account_credentials WHERE account_id = $1', [accountId]);
    if (account && (purpose !== 'verify' || !account.verified)) {
      const created = await client.query(`INSERT INTO account_email_challenges(account_id, purpose, token_hash, expires_at)
        VALUES ($1, $2, $3, clock_timestamp() + $4 * interval '1 minute')
        ON CONFLICT (account_id, purpose) DO UPDATE SET token_hash = EXCLUDED.token_hash,
          created_at = clock_timestamp(), expires_at = EXCLUDED.expires_at
        WHERE account_email_challenges.created_at < clock_timestamp() - interval '1 minute'
        RETURNING account_id`, [accountId, purpose, digest(code), purpose === 'verify' ? 30 : 15]);
      if (created.rowCount) recipient = account.email;
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK'); throw error;
  } finally { client.release(); }
  if (recipient) {
    try { await send({ to: recipient, purpose, code }); }
    catch (error) {
      // A retry is permitted if the provider failed. A newer code is never removed.
      await pool.query('DELETE FROM account_email_challenges WHERE token_hash = $1', [digest(code)]);
      throw error;
    }
  }
}

export async function requestPasswordReset(pool: Pool, email: string, send: SendAccountEmail) {
  const { rows } = await pool.query<{ account_id: string }>(
    'SELECT account_id FROM account_credentials WHERE email = $1', [email]);
  if (rows[0]) await requestAccountEmail(pool, rows[0].account_id, 'reset', send);
}

export async function consumeEmailCode(pool: Pool, code: string, password?: string, header?: string) {
  if (!validCode(code)) return false;
  const purpose: Purpose = password === undefined ? 'verify' : 'reset';
  const salt = password === undefined ? null : randomBytes(16);
  const key = password === undefined ? null : await derivePassword(password, salt!);
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // Account first, then challenge, matching issuance and password login.
    const found = await client.query<{ account_id: string }>(
      'SELECT account_id FROM account_email_challenges WHERE token_hash = $1 AND purpose = $2', [digest(code), purpose]);
    const accountId = found.rows[0]?.account_id;
    if (!accountId) { await client.query('COMMIT'); return false; }
    await client.query('SELECT id FROM accounts WHERE id = $1 FOR UPDATE', [accountId]);
    const valid = await client.query(`SELECT 1 FROM account_email_challenges
      WHERE account_id = $1 AND token_hash = $2 AND purpose = $3 AND expires_at > clock_timestamp() FOR UPDATE`,
    [accountId, digest(code), purpose]);
    if (!valid.rowCount) { await client.query('COMMIT'); return false; }
    if (purpose === 'verify') {
      const caller = await client.query(`SELECT 1 FROM account_sessions
        WHERE account_id = $1 AND token_hash = $2 AND expires_at > clock_timestamp()`, [accountId, nativeSessionHash(header)]);
      if (!caller.rowCount) { await client.query('COMMIT'); return false; }
      await client.query('UPDATE account_credentials SET email_verified = true WHERE account_id = $1', [accountId]);
      await client.query("DELETE FROM account_email_challenges WHERE account_id = $1 AND purpose = 'verify'", [accountId]);
    } else {
      await client.query('UPDATE account_credentials SET password_salt = $2, password_hash = $3, email_verified = true WHERE account_id = $1',
        [accountId, salt, key]);
      await client.query('DELETE FROM account_sessions WHERE account_id = $1', [accountId]);
      await client.query('DELETE FROM account_email_challenges WHERE account_id = $1', [accountId]);
    }
    await client.query('COMMIT');
    return true;
  } catch (error) {
    await client.query('ROLLBACK'); throw error;
  } finally { client.release(); }
}
