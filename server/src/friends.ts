import type { Pool } from 'pg';
import { profileActivitySql } from './profile-activity.js';
import type { PublicActivity } from './profile-activity.js';

export const friendActions = ['request', 'accept', 'remove', 'block', 'unblock'] as const;
export type FriendAction = typeof friendActions[number];
type Relation = 'friend' | 'incoming' | 'outgoing' | 'blocked';
type Contact = { profileId: string; displayName: string | null };
type FriendEntry = Contact & {
  relation: Relation;
  relationshipId: string | null;
  publicProfile: boolean;
  activity: PublicActivity | null;
};
type Relationship = { id: string; requestedBy: string; accepted: boolean };

export async function listFriends(pool: Pool, owner: string) {
  const { rows } = await pool.query<FriendEntry>(`
    WITH links AS (
      SELECT CASE WHEN low_profile_id = $1 THEN high_profile_id ELSE low_profile_id END AS peer_id,
        id, CASE WHEN accepted THEN 'friend' WHEN requested_by = $1 THEN 'outgoing' ELSE 'incoming' END AS relation
      FROM account_relationships WHERE low_profile_id = $1 OR high_profile_id = $1
      UNION ALL
      SELECT blocked_id, NULL, 'blocked' FROM account_blocks WHERE blocker_id = $1
    )
    SELECT account.profile_id AS "profileId",
      CASE WHEN links.relation <> 'blocked' OR account.visibility = 'public' THEN account.display_name END AS "displayName",
      links.id AS "relationshipId", links.relation, account.visibility = 'public' AS "publicProfile",
      CASE WHEN links.relation = 'friend' AND account.visibility = 'public' AND account.share_launcher_activity THEN
        (${profileActivitySql}) END AS activity
    FROM links JOIN accounts AS account ON account.profile_id = links.peer_id
    ORDER BY links.relation, account.display_name NULLS LAST, account.profile_id
  `, [owner]);
  return { contacts: rows };
}

export async function findFriendProfile(pool: Pool, owner: string, peer: string) {
  const { rows } = await pool.query<Contact>(`
    SELECT profile_id AS "profileId", display_name AS "displayName"
    FROM accounts
    WHERE profile_id = $2 AND profile_id <> $1 AND visibility = 'public'
      AND NOT EXISTS (
        SELECT 1 FROM account_blocks
        WHERE (blocker_id = $1 AND blocked_id = $2) OR (blocker_id = $2 AND blocked_id = $1)
      )
  `, [owner, peer]);
  return rows[0] ?? null;
}

export async function changeFriend(pool: Pool, owner: string, peer: string, action: FriendAction, relationshipId?: string) {
  if (owner === peer) return 'self';

  const pair = [owner, peer].sort();
  const client = await pool.connect();
  try {
    await client.query('BEGIN');

    const apply = async () => {
      const { rows: accounts } = await client.query<{ profile_id: string; visibility: string }>(`
        SELECT profile_id, visibility FROM accounts WHERE profile_id IN ($1, $2) ORDER BY profile_id FOR UPDATE
      `, pair);
      const target = accounts.find(({ profile_id }) => profile_id === peer);
      if (accounts.length !== 2 || !target)
        return action === 'remove' || action === 'unblock' ? 'ok' : 'unavailable';

      if (action === 'unblock') {
        await client.query('DELETE FROM account_blocks WHERE blocker_id = $1 AND blocked_id = $2', [owner, peer]);
        return 'ok';
      }

      if (action === 'remove') {
        await client.query('DELETE FROM account_relationships WHERE low_profile_id = $1 AND high_profile_id = $2 AND id = $3',
          [...pair, relationshipId]);
        return 'ok';
      }

      const { rows: [relationship] } = await client.query<Relationship>(`
        SELECT id, requested_by AS "requestedBy", accepted
        FROM account_relationships WHERE low_profile_id = $1 AND high_profile_id = $2
      `, pair);
      const { rows: blocks } = await client.query<{ blocker_id: string }>(`
        SELECT blocker_id FROM account_blocks
        WHERE (blocker_id = $1 AND blocked_id = $2) OR (blocker_id = $2 AND blocked_id = $1)
      `, pair);

      if (action === 'block') {
        if (blocks.some(({ blocker_id }) => blocker_id === owner)) return 'ok';
        if (!relationship && target.visibility !== 'public') return 'unavailable';
        await client.query('DELETE FROM account_relationships WHERE low_profile_id = $1 AND high_profile_id = $2', pair);
        await client.query('INSERT INTO account_blocks (blocker_id, blocked_id) VALUES ($1, $2)', [owner, peer]);
        return 'ok';
      }

      if (blocks.length) return 'unavailable';
      if (action === 'accept') {
        if (!relationship || relationship.id !== relationshipId) return 'unavailable';
        if (relationship.requestedBy === owner) return 'incoming_required';
        if (!relationship.accepted)
          await client.query('UPDATE account_relationships SET accepted = true WHERE id = $1', [relationship.id]);
        return 'ok';
      }

      if (relationship)
        return relationship.accepted || relationship.requestedBy === owner ? 'ok' : 'incoming_exists';
      if (target.visibility !== 'public') return 'unavailable';

      await client.query('INSERT INTO account_relationships (low_profile_id, high_profile_id, requested_by) VALUES ($1, $2, $3)', [...pair, owner]);
      return 'ok';
    };

    const result = await apply();
    await client.query('COMMIT');
    return result;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}
