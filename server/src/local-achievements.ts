import type { Pool } from 'pg';

export async function publishLocalProgress(pool: Pool, profileId: string, appId: number, ids: string[]) {
  await pool.query(`
    INSERT INTO local_achievement_progress (profile_id, app_id, unlocked_ids)
    VALUES ($1, $2, $3)
    ON CONFLICT (profile_id, app_id) DO UPDATE SET unlocked_ids = EXCLUDED.unlocked_ids
  `, [profileId, appId, ids]);
  return { status: 'shared' };
}

export async function unpublishLocalProgress(pool: Pool, profileId: string, appId: number) {
  await pool.query('DELETE FROM local_achievement_progress WHERE profile_id = $1 AND app_id = $2', [profileId, appId]);
  return { status: 'private' };
}

export async function compareLocalProgress(pool: Pool, viewer: string, appId: number) {
  const { rows } = await pool.query<{ profileId: string; displayName: string | null; unlockedIds: string[] }>(`
    SELECT peer.profile_id AS "profileId", peer.display_name AS "displayName", progress.unlocked_ids AS "unlockedIds"
    FROM local_achievement_progress AS progress
    JOIN accounts AS peer ON peer.profile_id = progress.profile_id AND peer.visibility IN ('public', 'friends')
    JOIN account_relationships AS friendship
      ON friendship.low_profile_id = LEAST(peer.profile_id, $1)
      AND friendship.high_profile_id = GREATEST(peer.profile_id, $1)
      AND friendship.accepted
    WHERE progress.app_id = $2 AND peer.profile_id <> $1 AND NOT EXISTS (
      SELECT 1 FROM account_blocks AS block
      WHERE (block.blocker_id = $1 AND block.blocked_id = peer.profile_id)
         OR (block.blocker_id = peer.profile_id AND block.blocked_id = $1)
    )
    ORDER BY peer.display_name NULLS LAST, peer.profile_id
  `, [viewer, appId]);
  const own = await pool.query('SELECT 1 FROM local_achievement_progress WHERE profile_id = $1 AND app_id = $2', [viewer, appId]);
  return { shared: Boolean(own.rowCount), friends: rows };
}
