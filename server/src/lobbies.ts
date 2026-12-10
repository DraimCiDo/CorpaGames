import { steamLobbyInvitation } from './steam-lobby.js';
import { createHash, randomBytes } from 'node:crypto';
import type { Pool, PoolClient } from 'pg';

export const lobbyModes = ['online_multiplayer', 'online_coop', 'lan', 'local_coop'] as const;
export type LobbyMode = typeof lobbyModes[number];
export type LobbyDraft = { gameId: string; mode: LobbyMode; visibility: 'public' | 'private'; capacity: number };

const noBlockedMembers = `NOT EXISTS (
  SELECT 1 FROM game_lobby_members AS member
  JOIN account_blocks AS block ON
    (block.blocker_id = $1 AND block.blocked_id = member.profile_id)
    OR (block.blocker_id = member.profile_id AND block.blocked_id = $1)
  WHERE member.lobby_id = lobby.id
)`;

const active = `lobby.expires_at > clock_timestamp()
  AND EXISTS (SELECT 1 FROM catalog_games WHERE id = lobby.game_id AND merged_into IS NULL)`;
const fields = `lobby.id, lobby.game_id AS "gameId",
  (SELECT title FROM catalog_games WHERE id = lobby.game_id) AS "gameTitle",
  lobby.mode, lobby.visibility, lobby.capacity,
  (SELECT count(*)::int FROM game_lobby_members WHERE lobby_id = lobby.id) AS "memberCount",
  lobby.expires_at AS "expiresAt"`;

const inviteHash = (code: string) => createHash('sha256').update(code).digest();
const ownerFriend = `EXISTS (
  SELECT 1 FROM account_relationships AS friend WHERE friend.accepted
    AND friend.low_profile_id = LEAST(lobby.owner_id, $1)
    AND friend.high_profile_id = GREATEST(lobby.owner_id, $1)
)`;

async function transaction<T>(pool: Pool, operation: (client: PoolClient) => Promise<T>) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const result = await operation(client);
    await client.query('COMMIT');
    return result;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

export async function listLobbyModes(pool: Pool, gameId: string) {
  const { rows } = await pool.query<{ mode: LobbyMode }>(`
    SELECT mode FROM catalog_lobby_modes JOIN catalog_games ON id = game_id
    WHERE game_id = $1 AND merged_into IS NULL ORDER BY mode
  `, [gameId]);
  return { modes: rows.map(({ mode }) => mode) };
}

export async function listLobbies(pool: Pool, viewer: string, gameId?: string) {
  const { rows } = await pool.query(`
    SELECT ${fields}, (lobby.owner_id = $1) AS owned
    FROM game_lobbies AS lobby
    WHERE ${active} AND (
      (lobby.game_id = $2 AND lobby.visibility = 'public' AND ${noBlockedMembers})
      OR ($2::uuid IS NULL AND EXISTS (
        SELECT 1 FROM game_lobby_members WHERE lobby_id = lobby.id AND profile_id = $1
      ) AND (lobby.owner_id = $1 OR ${noBlockedMembers}))
    )
    ORDER BY lobby.created_at DESC, lobby.id LIMIT 50
  `, [viewer, gameId ?? null]);
  return { lobbies: rows };
}

export async function createLobby(pool: Pool, owner: string, draft: LobbyDraft) {
  return transaction(pool, async (client) => {
    const mode = await client.query(`
      SELECT 1 FROM catalog_lobby_modes JOIN catalog_games ON id = game_id
      WHERE game_id = $1 AND mode = $2 AND merged_into IS NULL
    `, [draft.gameId, draft.mode]);
    if (!mode.rowCount) return { status: 'unsupported_mode' } as const;
    await client.query('DELETE FROM game_lobbies WHERE owner_id = $1 AND expires_at <= clock_timestamp()', [owner]);
    const { rows: [created] } = await client.query<{ id: string }>(`
      INSERT INTO game_lobbies (owner_id, game_id, mode, visibility, capacity)
      VALUES ($1, $2, $3, $4, $5) ON CONFLICT (owner_id) DO NOTHING RETURNING id
    `, [owner, draft.gameId, draft.mode, draft.visibility, draft.capacity]);
    if (created) {
      await client.query('INSERT INTO game_lobby_members (lobby_id, profile_id) VALUES ($1, $2)', [created.id, owner]);
      return { status: 'created', id: created.id } as const;
    }
    const { rows: [existing] } = await client.query<{ id: string; same: boolean }>(`
      SELECT id, (game_id = $2 AND mode = $3 AND visibility = $4 AND capacity = $5) AS same
      FROM game_lobbies WHERE owner_id = $1 AND expires_at > clock_timestamp()
    `, [owner, draft.gameId, draft.mode, draft.visibility, draft.capacity]);
    if (existing?.same) return { status: 'existing', id: existing.id } as const;
    return { status: 'already_hosting' } as const;
  });
}

export async function readLobby(pool: Pool, viewer: string, lobbyId: string) {
  const { rows } = await pool.query(`
    SELECT ${fields}, lobby.owner_id AS "ownerId", lobby.steam_invitation AS "steamInvitation", (
      SELECT jsonb_build_object('edition', setup.edition, 'store', setup.store, 'platform', setup.platform,
        'build', setup.build, 'runtime', setup.runtime, 'mode', setup.mode, 'crossplayGroup', setup.crossplay_group)
      FROM catalog_lobby_compatibility AS setup
      WHERE setup.game_id = lobby.game_id AND setup.mode = lobby.mode AND setup.status = 'manual'
        AND setup.edition = lobby.connection_setup->>'edition' AND setup.store = lobby.connection_setup->>'store'
        AND setup.platform = lobby.connection_setup->>'platform' AND setup.build = lobby.connection_setup->>'build'
        AND setup.runtime = lobby.connection_setup->>'runtime'
    ) AS setup, (
      SELECT jsonb_agg(jsonb_build_object(
        'profileId', account.profile_id, 'ready', member.ready,
        'displayName', CASE WHEN account.profile_id = $1 OR account.visibility = 'public'
          OR (account.visibility = 'friends' AND EXISTS (
            SELECT 1 FROM account_relationships AS friend WHERE friend.accepted
              AND friend.low_profile_id = LEAST(account.profile_id, $1)
              AND friend.high_profile_id = GREATEST(account.profile_id, $1)
          )) THEN account.display_name ELSE NULL END
      ) ORDER BY member.joined_at, account.profile_id)
      FROM game_lobby_members AS member JOIN accounts AS account USING (profile_id)
      WHERE member.lobby_id = lobby.id AND NOT EXISTS (
        SELECT 1 FROM account_blocks AS block
        WHERE (block.blocker_id = $1 AND block.blocked_id = member.profile_id)
          OR (block.blocker_id = member.profile_id AND block.blocked_id = $1)
      )
     ) AS members, COALESCE((
      SELECT jsonb_agg(to_jsonb(message) ORDER BY message.id::bigint) FROM (
        SELECT id::text, sender_id AS "senderId", client_id AS "clientId", body, sent_at AS "sentAt"
        FROM game_lobby_messages WHERE lobby_id = lobby.id AND NOT EXISTS (
          SELECT 1 FROM account_blocks WHERE (blocker_id = $1 AND blocked_id = sender_id)
            OR (blocker_id = sender_id AND blocked_id = $1)
        ) ORDER BY id DESC LIMIT 100
      ) AS message
    ), '[]'::jsonb) AS messages
    FROM game_lobbies AS lobby WHERE lobby.id = $2 AND ${active} AND (lobby.owner_id = $1 OR ${noBlockedMembers})
      AND EXISTS (SELECT 1 FROM game_lobby_members WHERE lobby_id = lobby.id AND profile_id = $1)
  `, [viewer, lobbyId]);
  return rows[0] ?? null;
}

export async function joinLobby(pool: Pool, viewer: string, lobbyId: string, code?: string, invitationId?: string) {
  return transaction(pool, async (client) => {
    const { rows: [lobby] } = await client.query<{ capacity: number }>(`
      SELECT capacity FROM game_lobbies AS lobby WHERE lobby.id = $1 AND ${active} FOR UPDATE
    `, [lobbyId]);
    if (!lobby) return 'unavailable';
    await client.query(`
      SELECT profile_id FROM accounts
      WHERE profile_id = $1 OR profile_id IN (SELECT profile_id FROM game_lobby_members WHERE lobby_id = $2)
      ORDER BY profile_id FOR UPDATE
    `, [viewer, lobbyId]);
    let invitation: { accepted: boolean } | undefined;
    if (invitationId) {
      const { rows } = await client.query<{ accepted: boolean }>(`
        SELECT invite.accepted FROM game_lobby_invitations AS invite JOIN game_lobbies AS lobby ON lobby.id = invite.lobby_id
        WHERE invite.recipient_id = $1 AND invite.lobby_id = $2 AND invite.id = $3
          AND invite.expires_at > clock_timestamp() AND ${ownerFriend}
        FOR UPDATE OF invite
      `, [viewer, lobbyId, invitationId]);
      invitation = rows[0];
      if (!invitation) return 'unavailable';
    }
    const { rows: [access] } = await client.query<{ joined: boolean; member_count: number }>(`
      SELECT (SELECT count(*)::int FROM game_lobby_members WHERE lobby_id = lobby.id) AS member_count,
        member.joined
      FROM game_lobbies AS lobby CROSS JOIN LATERAL (
        SELECT EXISTS (SELECT 1 FROM game_lobby_members WHERE lobby_id = lobby.id AND profile_id = $1) AS joined
      ) AS member
      WHERE lobby.id = $2 AND ${active} AND ${noBlockedMembers}
        AND (member.joined OR lobby.visibility = 'public'
          OR (lobby.invite_expires_at > clock_timestamp() AND lobby.invite_hash = $3) OR $4::boolean)
    `, [viewer, lobbyId, code ? inviteHash(code) : null, Boolean(invitation && !invitation.accepted)]);
    if (!access) return 'unavailable';
    if (!access.joined) {
      if (invitation?.accepted) return 'unavailable';
      if (access.member_count >= lobby.capacity) return 'lobby_full';
      await client.query('INSERT INTO game_lobby_members (lobby_id, profile_id) VALUES ($1, $2)', [lobbyId, viewer]);
    }
    if (invitation && !invitation.accepted)
      await client.query('UPDATE game_lobby_invitations SET accepted = true WHERE id = $1', [invitationId]);
    return 'joined';
  });
}

export async function inviteLobbyFriend(pool: Pool, owner: string, lobbyId: string, recipient: string) {
  const result = await pool.query(`
    INSERT INTO game_lobby_invitations (lobby_id, recipient_id)
    SELECT lobby.id, $1 FROM game_lobbies AS lobby
    WHERE lobby.owner_id = $2 AND lobby.id = $3 AND ${active} AND ${ownerFriend} AND ${noBlockedMembers}
      AND NOT EXISTS (SELECT 1 FROM game_lobby_members WHERE lobby_id = lobby.id AND profile_id = $1)
    ON CONFLICT (lobby_id, recipient_id) DO UPDATE SET
      id = CASE WHEN game_lobby_invitations.accepted OR game_lobby_invitations.expires_at <= clock_timestamp()
        THEN EXCLUDED.id ELSE game_lobby_invitations.id END,
      expires_at = CASE WHEN game_lobby_invitations.accepted OR game_lobby_invitations.expires_at <= clock_timestamp()
        THEN EXCLUDED.expires_at ELSE game_lobby_invitations.expires_at END,
      accepted = false
  `, [recipient, owner, lobbyId]);
  return result.rowCount === 1;
}

export async function listLobbyInvitations(pool: Pool, viewer: string) {
  const { rows } = await pool.query(`
    SELECT invite.id, lobby.id AS "lobbyId", game.title AS "gameTitle", lobby.mode,
      sender.display_name AS "senderName", LEAST(invite.expires_at, lobby.expires_at) AS "expiresAt"
    FROM game_lobby_invitations AS invite
    JOIN game_lobbies AS lobby ON lobby.id = invite.lobby_id
    JOIN catalog_games AS game ON game.id = lobby.game_id
    JOIN accounts AS sender ON sender.profile_id = lobby.owner_id
    WHERE invite.recipient_id = $1 AND NOT invite.accepted AND invite.expires_at > clock_timestamp()
      AND ${active} AND ${ownerFriend} AND ${noBlockedMembers}
      AND NOT EXISTS (SELECT 1 FROM game_lobby_members WHERE lobby_id = lobby.id AND profile_id = $1)
    ORDER BY invite.expires_at DESC, invite.id LIMIT 50
  `, [viewer]);
  return { invitations: rows };
}

export async function acceptLobbyInvitation(pool: Pool, viewer: string, invitationId: string) {
  const { rows: [invitation] } = await pool.query<{ lobby_id: string }>(
    'SELECT lobby_id FROM game_lobby_invitations WHERE recipient_id = $1 AND id = $2', [viewer, invitationId]);
  if (!invitation) return { status: 'unavailable' };
  const status = await joinLobby(pool, viewer, invitation.lobby_id, undefined, invitationId);
  return { status, lobbyId: invitation.lobby_id };
}

export async function declineLobbyInvitation(pool: Pool, viewer: string, invitationId: string) {
  const { rowCount } = await pool.query(
    'DELETE FROM game_lobby_invitations WHERE recipient_id = $1 AND id = $2 AND NOT accepted', [viewer, invitationId]);
  return rowCount === 1;
}
export async function leaveLobby(pool: Pool, viewer: string, lobbyId: string) {
  return transaction(pool, async (client) => {
    const { rows: [lobby] } = await client.query<{ owner_id: string }>(
      'SELECT owner_id FROM game_lobbies WHERE id = $1 FOR UPDATE', [lobbyId]);
    if (!lobby) return [];
    const { rows } = await client.query<{ profile_id: string }>(
      'SELECT profile_id FROM game_lobby_members WHERE lobby_id = $1', [lobbyId]);
    if (!rows.some(row => row.profile_id === viewer)) return [];
    if (lobby.owner_id === viewer)
      await client.query('DELETE FROM game_lobbies WHERE id = $1', [lobbyId]);
    else
      await client.query('DELETE FROM game_lobby_members WHERE lobby_id = $1 AND profile_id = $2', [lobbyId, viewer]);
    return rows.map(row => row.profile_id);
  });
}

export async function setLobbyReady(pool: Pool, viewer: string, lobbyId: string, ready: boolean) {
  const result = await pool.query(`
    UPDATE game_lobby_members AS member SET ready = $3 FROM game_lobbies AS lobby
    WHERE lobby.id = $2 AND member.lobby_id = lobby.id AND member.profile_id = $1
      AND ${active} AND (lobby.owner_id = $1 OR ${noBlockedMembers})
  `, [viewer, lobbyId, ready]);
  return result.rowCount === 1;
}

export async function renewLobby(pool: Pool, owner: string, lobbyId: string) {
  const { rows } = await pool.query<{ expiresAt: Date }>(`
    UPDATE game_lobbies AS lobby SET expires_at = clock_timestamp() + interval '90 seconds'
    WHERE lobby.id = $2 AND lobby.owner_id = $1 AND ${active}
    RETURNING expires_at AS "expiresAt"
  `, [owner, lobbyId]);
  return rows[0] ?? null;
}

export async function issueLobbyInvite(pool: Pool, owner: string, lobbyId: string) {
  const code = randomBytes(24).toString('base64url');
  const { rows: [invite] } = await pool.query<{ expiresAt: Date }>(`
    UPDATE game_lobbies AS lobby SET invite_hash = $3, invite_expires_at = clock_timestamp() + interval '10 minutes'
    WHERE lobby.id = $2 AND lobby.owner_id = $1 AND lobby.visibility = 'private' AND ${active}
    RETURNING invite_expires_at AS "expiresAt"
  `, [owner, lobbyId, inviteHash(code)]);
  return invite ? { code, expiresAt: invite.expiresAt } : null;
}

// A room lock serializes admission, departure and messages. Account locks use the
// same order as friendships so a committed block immediately prevents sending.
export function sendLobbyMessage(pool: Pool, viewer: string, lobbyId: string,
  draft: { clientId: string; body: string }) {
  return transaction(pool, async (client) => {
    const locked = await client.query(`SELECT id FROM game_lobbies AS lobby
      WHERE id = $1 AND ${active} FOR UPDATE`, [lobbyId]);
    if (!locked.rowCount) return null;
    await client.query(`SELECT profile_id FROM accounts WHERE profile_id = $1 OR profile_id IN (
      SELECT profile_id FROM game_lobby_members WHERE lobby_id = $2
    ) ORDER BY profile_id FOR UPDATE`, [viewer, lobbyId]);
    const access = await client.query(`SELECT 1 FROM game_lobbies AS lobby
      WHERE id = $2 AND ${active} AND ${noBlockedMembers}
        AND EXISTS (SELECT 1 FROM game_lobby_members WHERE lobby_id = $2 AND profile_id = $1)`, [viewer, lobbyId]);
    if (!access.rowCount) return null;
    const { rows: [prior] } = await client.query(`SELECT id::text, body FROM game_lobby_messages
      WHERE lobby_id = $1 AND sender_id = $2 AND client_id = $3`, [lobbyId, viewer, draft.clientId]);
    if (prior) return { status: prior.body === draft.body ? 'replayed' : 'client_id_conflict', id: prior.id } as const;
    const { rows: [account] } = await client.query<{ suspended: boolean }>(
      'SELECT chat_send_suspended_until > clock_timestamp() AS suspended FROM accounts WHERE profile_id = $1', [viewer]);
    if (account.suspended) return { status: 'chat_suspended' } as const;
    const rate = await client.query(`SELECT 1 FROM game_lobby_messages WHERE sender_id = $1
      AND sent_at > clock_timestamp() - interval '1 minute' LIMIT 1 OFFSET 29`, [viewer]);
    if (rate.rowCount) return { status: 'rate_limited' } as const;
    const { rows: [message] } = await client.query<{ id: string }>(`INSERT INTO game_lobby_messages
      (lobby_id, sender_id, client_id, body) VALUES ($1, $2, $3, $4) RETURNING id::text`,
    [lobbyId, viewer, draft.clientId, draft.body]);
    return { status: 'created', id: message.id } as const;
  });
}

export async function lobbyMembers(pool: Pool, lobbyId: string) {
  const { rows } = await pool.query<{ profile_id: string }>(
    'SELECT profile_id FROM game_lobby_members WHERE lobby_id = $1', [lobbyId]);
  return rows.map(row => row.profile_id);
}

export async function setSteamLobbyInvitation(pool: Pool, owner: string, lobbyId: string, invitation: string) {
  const parsed = invitation ? steamLobbyInvitation(invitation) : null;
  if (invitation && !parsed) return 'invalid';
  const { rowCount } = await pool.query(`UPDATE game_lobbies AS lobby SET steam_invitation = $3
    WHERE lobby.id = $2 AND lobby.owner_id = $1 AND ${active}
      AND lobby.mode IN ('online_coop', 'online_multiplayer')
      AND ($4::text IS NULL OR EXISTS (SELECT 1 FROM catalog_game_references
        WHERE game_id = lobby.game_id AND namespace = 'steam' AND external_id = $4))`,
  [owner, lobbyId, parsed?.url ?? null, parsed?.appId ?? null]);
  return rowCount ? 'saved' : 'unavailable';
}

export async function setLobbySetup(pool: Pool, owner: string, lobbyId: string, setup: Record<string, string>) {
  return transaction(pool, async client => {
    const { rowCount } = await client.query(`UPDATE game_lobbies AS lobby
      SET connection_setup = $3::jsonb, steam_invitation = NULL
      FROM catalog_lobby_compatibility AS entry
      WHERE lobby.id = $2 AND lobby.owner_id = $1 AND ${active}
        AND entry.game_id = lobby.game_id AND entry.mode = lobby.mode AND entry.status = 'manual'
        AND entry.edition = $3::jsonb->>'edition' AND entry.store = $3::jsonb->>'store'
        AND entry.platform = $3::jsonb->>'platform' AND entry.build = $3::jsonb->>'build'
        AND entry.runtime = $3::jsonb->>'runtime'`, [owner, lobbyId, JSON.stringify(setup)]);
    if (rowCount) await client.query('UPDATE game_lobby_members SET ready = false WHERE lobby_id = $1', [lobbyId]);
    return Boolean(rowCount);
  });
}
