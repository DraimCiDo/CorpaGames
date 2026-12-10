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
  canViewProfile: boolean;
  activity: PublicActivity | null;
  unreadMessages: number;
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
      (account.visibility = 'public' OR (links.relation = 'friend' AND account.visibility = 'friends')) AS "canViewProfile",
      CASE WHEN links.relation = 'friend' THEN (
        SELECT count(*)::int FROM direct_messages AS message
        WHERE message.low_profile_id = LEAST(account.profile_id, $1)
          AND message.high_profile_id = GREATEST(account.profile_id, $1)
          AND message.sender_id = account.profile_id
          AND message.id > COALESCE((
            SELECT last_read_id FROM direct_message_reads AS marker
            WHERE marker.low_profile_id = message.low_profile_id AND marker.high_profile_id = message.high_profile_id
              AND marker.reader_id = $1
          ), 0)
      ) ELSE 0 END AS "unreadMessages",
      CASE WHEN links.relation = 'friend' AND account.visibility IN ('public', 'friends') AND account.share_launcher_activity THEN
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

export async function searchFriendProfiles(pool: Pool, owner: string, name: string) {
  const prefix = name.replace(/[\\%_]/g, '\\$&') + '%';
  const { rows } = await pool.query<Contact>(`
    SELECT profile_id AS "profileId", display_name AS "displayName"
    FROM accounts
    WHERE profile_id <> $1 AND visibility = 'public'
      AND lower(display_name) LIKE lower($2)
      AND NOT EXISTS (
        SELECT 1 FROM account_blocks
        WHERE (blocker_id = $1 AND blocked_id = accounts.profile_id)
          OR (blocker_id = accounts.profile_id AND blocked_id = $1)
      )
    ORDER BY (lower(display_name) = lower($3)) DESC, lower(display_name), profile_id
    LIMIT 21
  `, [owner, prefix, name]);
  return { profiles: rows.slice(0, 20), truncated: rows.length > 20 };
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
        const { rowCount } = await client.query('DELETE FROM account_blocks WHERE blocker_id = $1 AND blocked_id = $2', [owner, peer]);
        return rowCount ? 'changed' : 'ok';
      }

      if (action === 'remove') {
        const { rowCount } = await client.query('DELETE FROM account_relationships WHERE low_profile_id = $1 AND high_profile_id = $2 AND id = $3',
          [...pair, relationshipId]);
        return rowCount ? 'changed' : 'ok';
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
        if (!relationship && target.visibility !== 'public') {
          const sharedLobby = await client.query(`
            SELECT 1 FROM game_lobby_members AS mine
            JOIN game_lobby_members AS theirs ON theirs.lobby_id = mine.lobby_id
            JOIN game_lobbies AS lobby ON lobby.id = mine.lobby_id
            JOIN catalog_games AS game ON game.id = lobby.game_id
            WHERE mine.profile_id = $1 AND theirs.profile_id = $2
              AND lobby.expires_at > clock_timestamp() AND game.merged_into IS NULL
            LIMIT 1
          `, [owner, peer]);
          if (!sharedLobby.rowCount) return 'unavailable';
        }
        await client.query('DELETE FROM account_relationships WHERE low_profile_id = $1 AND high_profile_id = $2', pair);
        await client.query('INSERT INTO account_blocks (blocker_id, blocked_id) VALUES ($1, $2)', [owner, peer]);
        return relationship ? 'changed' : 'ok';
      }

      if (blocks.length) return 'unavailable';
      if (action === 'accept') {
        if (!relationship || relationship.id !== relationshipId) return 'unavailable';
        if (relationship.requestedBy === owner) return 'incoming_required';
        if (relationship.accepted) return 'ok';
        await client.query('UPDATE account_relationships SET accepted = true WHERE id = $1', [relationship.id]);
        return 'changed';
      }

      if (relationship)
        return relationship.accepted || relationship.requestedBy === owner ? 'ok' : 'incoming_exists';
      if (target.visibility !== 'public') return 'unavailable';

      await client.query('INSERT INTO account_relationships (low_profile_id, high_profile_id, requested_by) VALUES ($1, $2, $3)', [...pair, owner]);
      return 'changed';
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
