import { createHash, randomBytes } from 'node:crypto';
import type { Pool } from 'pg';

export type LegacyContact = { ownKey: string; peerKey: string };

function tokenHash(code: string) {
  return createHash('sha256').update(code).digest();
}

export async function issueTransfer(pool: Pool, owner: string, contact: LegacyContact) {
  const code = randomBytes(18).toString('base64url');
  await pool.query(`
    INSERT INTO legacy_contact_transfers (issuer_id, token_hash, issuer_key, recipient_key, expires_at)
    VALUES ($1, $2, $3, $4, statement_timestamp() + interval '15 minutes')
    ON CONFLICT (issuer_id) DO UPDATE SET token_hash = EXCLUDED.token_hash,
      issuer_key = EXCLUDED.issuer_key, recipient_key = EXCLUDED.recipient_key,
      expires_at = EXCLUDED.expires_at, redeemed_by = NULL
  `, [owner, tokenHash(code), contact.ownKey, contact.peerKey]);
  return { code, expiresIn: 900 };
}

export async function redeemTransfer(pool: Pool, owner: string, contact: LegacyContact, code: string) {
  const digest = tokenHash(code);
  const { rows: [candidate] } = await pool.query<{ issuer_id: string }>(
    'SELECT issuer_id FROM legacy_contact_transfers WHERE token_hash = $1 AND expires_at > statement_timestamp()',
    [digest],
  );
  if (!candidate || candidate.issuer_id === owner) return null;
  const issuer = candidate.issuer_id;
  const pair = [owner, issuer].sort();

  const client = await pool.connect();
  try {
    await client.query('BEGIN');

    // Use the same row order as friendship mutations and chat.
    await client.query('SELECT profile_id FROM accounts WHERE profile_id IN ($1, $2) ORDER BY profile_id FOR UPDATE', pair);
    const { rows: [ticket] } = await client.query<{ redeemed_by: string | null }>(`
      SELECT redeemed_by FROM legacy_contact_transfers
      WHERE issuer_id = $1 AND token_hash = $2 AND issuer_key = $3 AND recipient_key = $4
        AND expires_at > clock_timestamp()
        AND NOT EXISTS (
          SELECT 1 FROM account_blocks
          WHERE (blocker_id = $1 AND blocked_id = $5) OR (blocker_id = $5 AND blocked_id = $1)
        )
      FOR UPDATE
    `, [issuer, digest, contact.peerKey, contact.ownKey, owner]);

    if (ticket && ticket.redeemed_by === null) {
      await client.query(`
        INSERT INTO account_relationships (low_profile_id, high_profile_id, requested_by, accepted)
        VALUES ($1, $2, $3, true)
        ON CONFLICT (low_profile_id, high_profile_id) DO UPDATE SET accepted = true
      `, [...pair, issuer]);
      await client.query('UPDATE legacy_contact_transfers SET redeemed_by = $1 WHERE issuer_id = $2', [owner, issuer]);
    }
    await client.query('COMMIT');
    return ticket && (ticket.redeemed_by === null || ticket.redeemed_by === owner)
      ? { issuer, changed: ticket.redeemed_by === null } : null;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}
