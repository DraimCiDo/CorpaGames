import { Readable } from 'node:stream';
import { timingSafeEqual } from 'node:crypto';
import type { Pool, PoolClient } from 'pg';
import { derivePassword, nativeSessionHash } from './native-auth.js';

// Explicit column lists keep authentication secrets and future internal fields
// out of exports. All queries run under one consistent, read-only snapshot.
const datasets = [
  ['profile_customization', 'SELECT summary, theme, favorite_genres, show_friends, avatar, cover FROM profile_customizations WHERE profile_id = $1'],
  ['profile', `SELECT profile_id, issuer, subject, display_name, visibility, created_at,
    share_play_time, share_launcher_activity, email, email_verified
    FROM accounts LEFT JOIN account_credentials ON account_id = id WHERE profile_id = $1`],
  ['devices', `SELECT session.id, device_name, session.created_at, last_used_at, expires_at
    FROM account_sessions AS session JOIN accounts ON accounts.id = session.account_id WHERE profile_id = $1`],
  ['play_time', `SELECT session_id, ordinal, game_id, started_at_ms, duration_ms
    FROM play_time_intervals WHERE profile_id = $1 ORDER BY session_id, ordinal`],
  ['contacts', `SELECT id, low_profile_id, high_profile_id, requested_by, accepted
    FROM account_relationships WHERE $1 IN (low_profile_id, high_profile_id)`],
  ['blocks', 'SELECT blocked_id FROM account_blocks WHERE blocker_id = $1'],
  ['messages', `SELECT id::text, low_profile_id, high_profile_id, sender_id, client_id, body, sent_at
    FROM direct_messages AS message WHERE sender_id = $1 OR (
      $1 IN (low_profile_id, high_profile_id) AND EXISTS (
        SELECT 1 FROM account_relationships AS friend WHERE friend.low_profile_id = message.low_profile_id
          AND friend.high_profile_id = message.high_profile_id AND friend.accepted
      ) AND NOT EXISTS (SELECT 1 FROM account_blocks AS block
        WHERE block.blocker_id IN (message.low_profile_id, message.high_profile_id)
          AND block.blocked_id IN (message.low_profile_id, message.high_profile_id))
    ) ORDER BY message.id`],
  ['message_reads', `SELECT low_profile_id, high_profile_id, last_read_id::text
    FROM direct_message_reads WHERE reader_id = $1`],
  ['message_reports', `SELECT message_id::text, reason, created_at FROM chat_message_reports WHERE reporter_id = $1`],
  ['profile_reports', `SELECT id, target_id, client_id, reason, display_name, created_at
    FROM account_profile_reports WHERE reporter_id = $1`],
  ['contact_transfers', `SELECT issuer_id, issuer_key, recipient_key, expires_at, redeemed_by
    FROM legacy_contact_transfers WHERE issuer_id = $1 OR redeemed_by = $1`],
  ['achievements', 'SELECT app_id::text, unlocked_ids FROM local_achievement_progress WHERE profile_id = $1'],
  ['providers', `SELECT provider, wallet.subject, linked_at FROM wallet_verified_accounts AS wallet
    JOIN accounts ON accounts.id = wallet.account_id WHERE profile_id = $1`],
  ['wallet', `SELECT ledger.id::text, achievement_id, delta, provider, evidence_id, policy_version,
    rarity_percent::text, unlocked_at, recorded_at, reverses_id::text, reason FROM wallet_ledger AS ledger
    JOIN accounts ON accounts.id = ledger.account_id WHERE profile_id = $1 ORDER BY ledger.id`],
  ['save_streams', `SELECT game_id, slot, generation, head_id FROM cloud_save_streams AS stream
    JOIN accounts ON accounts.id = stream.account_id WHERE profile_id = $1`],
  ['save_versions', `SELECT version.game_id, version.slot, version.id, fingerprint, parent_id, device,
    version.created_at, published, object.manifest, object.size_bytes FROM cloud_save_versions AS version
    JOIN accounts ON accounts.id = version.account_id LEFT JOIN cloud_save_objects AS object ON object.id = version.object_id
    WHERE profile_id = $1 ORDER BY version.created_at, version.id`],
  ['lobbies', `SELECT lobby.id, owner_id, game_id, mode, visibility, capacity, lobby.created_at, expires_at, member.ready
    FROM game_lobby_members AS member JOIN game_lobbies AS lobby ON lobby.id = member.lobby_id WHERE member.profile_id = $1`],
  ['lobby_messages', `SELECT id::text, lobby_id, client_id, body, sent_at FROM game_lobby_messages WHERE sender_id = $1 ORDER BY game_lobby_messages.id`],
  ['lobby_invitations', `SELECT id, lobby_id, expires_at, accepted FROM game_lobby_invitations WHERE recipient_id = $1`],
] as const;

export function exportAccountData(pool: Pool, profileId: string) {
  return Readable.from((async function* () {
    const client = await pool.connect();
    let transaction = false;
    try {
      await client.query('BEGIN ISOLATION LEVEL REPEATABLE READ READ ONLY');
      transaction = true;
      const owner = await client.query('SELECT 1 FROM accounts WHERE profile_id = $1', [profileId]);
      if (!owner.rowCount) throw new Error('Account export unavailable');
      const line = (value: unknown) => JSON.stringify(value) + '\n';
      yield line({ kind: 'header', format: 'corpagames-account', version: 1, profileId, exportedAt: new Date().toISOString() });
      let records = 0;
      for (const [index, [kind, query]] of datasets.entries()) {
        const cursor = `account_export_${index}`;
        await client.query(`DECLARE ${cursor} NO SCROLL CURSOR FOR ${query}`, [profileId]);
        while (true) {
          const { rows } = await client.query(`FETCH FORWARD 128 FROM ${cursor}`);
          for (const data of rows) { yield line({ kind, data }); ++records; }
          if (rows.length < 128) break;
        }
        await client.query(`CLOSE ${cursor}`);
      }
      await client.query('COMMIT');
      transaction = false;
      yield line({ kind: 'end', records });
    } finally {
      try { if (transaction) await client.query('ROLLBACK'); }
      finally { client.release(); }
    }
  })());
}

async function withNativePassword<T>(pool: Pool, header: string | undefined, profileId: string, password: string,
  operation: (client: PoolClient, accountId: string) => Promise<T>, options: { lockLobbies?: boolean } = {},
) {
  const hash = nativeSessionHash(header);
  if (!hash) return { status: 'unsupported_identity' } as const;
  const { rows: [credential] } = await pool.query<{ id: string; profile_id: string; password_salt: Buffer; password_hash: Buffer }>(`
    SELECT account.id, profile_id, password_salt, password_hash FROM accounts AS account
    JOIN account_credentials ON account_id = account.id JOIN account_sessions AS session USING (account_id)
    WHERE session.token_hash = $1 AND session.expires_at > clock_timestamp()`, [hash]);
  if (!credential) return { status: 'unauthenticated' } as const;
  if (credential.profile_id !== profileId) return { status: 'account_changed' } as const;
  const key = await derivePassword(password, credential.password_salt);
  if (!timingSafeEqual(key, credential.password_hash)) return { status: 'invalid_password' } as const;
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // Lobby admission locks the room before accounts. Take this rare deletion
    // lock before the account to avoid a cascade/admission lock-order inversion.
    // Ordinary room reads remain available while this short transaction runs.
    if (options.lockLobbies) await client.query('LOCK TABLE game_lobbies IN EXCLUSIVE MODE');
    await client.query('SELECT id FROM accounts WHERE id = $1 FOR UPDATE', [credential.id]);
    const current = await client.query<{ password_hash: Buffer }>(`SELECT password_hash FROM account_credentials
      JOIN account_sessions USING (account_id) WHERE account_id = $1 AND token_hash = $2 AND expires_at > clock_timestamp()`,
    [credential.id, hash]);
    if (!current.rows[0]) { await client.query('COMMIT'); return { status: 'unauthenticated' } as const; }
    if (!timingSafeEqual(key, current.rows[0].password_hash)) {
      await client.query('COMMIT'); return { status: 'invalid_password' } as const;
    }
    const value = await operation(client, credential.id);
    await client.query('COMMIT');
    return { status: 'confirmed', value } as const;
  } catch (error) { await client.query('ROLLBACK'); throw error; }
  finally { client.release(); }
}

export async function deleteNativeAccount(pool: Pool, header: string | undefined, profileId: string, password: string) {
  const result = await withNativePassword(pool, header, profileId, password, async (client, accountId) => {
    const { rows: affected } = await client.query<{ profile_id: string }>(`
      SELECT profile_id FROM game_lobby_members WHERE lobby_id IN (
        SELECT lobby_id FROM game_lobby_members WHERE profile_id = $1
      ) UNION SELECT CASE WHEN low_profile_id = $1 THEN high_profile_id ELSE low_profile_id END
        FROM account_relationships WHERE $1 IN (low_profile_id, high_profile_id)`, [profileId]);
    await client.query('DELETE FROM accounts WHERE id = $1', [accountId]);
    return affected.map(row => row.profile_id);
  }, { lockLobbies: true });
  return result.status === 'confirmed' ? { status: 'deleted', affected: result.value } as const : result;
}

export async function listAccountProviders(pool: Pool, profileId: string) {
  const { rows } = await pool.query(`SELECT provider, linked.subject, linked_at AS "linkedAt"
    FROM wallet_verified_accounts AS linked JOIN accounts ON accounts.id = linked.account_id
    WHERE profile_id = $1 ORDER BY provider, linked.subject`, [profileId]);
  return { providers: rows };
}

export async function unlinkNativeProvider(pool: Pool, header: string | undefined, profileId: string, password: string,
  provider: string, subject: string) {
  const result = await withNativePassword(pool, header, profileId, password, async (client, accountId) => {
    await client.query('DELETE FROM wallet_verified_accounts WHERE account_id = $1 AND provider = $2 AND subject = $3',
      [accountId, provider, subject]);
  });
  return result.status === 'confirmed' ? { status: 'unlinked' } as const : result;
}
