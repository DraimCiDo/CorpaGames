import type { Pool } from 'pg';
import type { AccountIdentity } from './oidc.js';

export type ActivityVisibility = { sharePlayTime: boolean; shareLauncherActivity: boolean };
export type PublicActivity = { online: boolean; game: { id: string; title: string } | null };

const visibilityFields = 'share_play_time AS "sharePlayTime", share_launcher_activity AS "shareLauncherActivity"';
type IdentityKey = Pick<AccountIdentity, 'issuer' | 'subject'>;

export async function readActivityVisibility(pool: Pool, identity: IdentityKey): Promise<ActivityVisibility | null> {
  const { rows } = await pool.query<ActivityVisibility>(`SELECT ${visibilityFields}
    FROM accounts WHERE issuer = $1 AND subject = $2`, [identity.issuer, identity.subject]);
  return rows[0] ?? null;
}

export async function updateActivityVisibility(pool: Pool, identity: IdentityKey, visibility: ActivityVisibility) {
  const { rows } = await pool.query<ActivityVisibility>(`UPDATE accounts
    SET share_play_time = $3, share_launcher_activity = $4
    WHERE issuer = $1 AND subject = $2 RETURNING ${visibilityFields}`,
  [identity.issuer, identity.subject, visibility.sharePlayTime, visibility.shareLauncherActivity]);
  return rows[0] ?? null;
}

export async function refreshLauncherPresence(pool: Pool, sessionHash: Buffer, gameId: string | null) {
  const result = await pool.query(`
    INSERT INTO launcher_presence (session_hash, game_id)
    SELECT token_hash, $2 FROM account_sessions WHERE token_hash = $1 AND expires_at > now() FOR KEY SHARE
    ON CONFLICT (session_hash) DO UPDATE SET game_id = excluded.game_id, updated_at = now()
  `, [sessionHash, gameId]);
  return result.rowCount !== 0;
}
