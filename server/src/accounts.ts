import type { Pool } from 'pg';
import type { AccountIdentity } from './oidc.js';
import { profileActivitySql } from './profile-activity.js';
import type { PublicActivity } from './profile-activity.js';
import type { Customization } from './profile-customization.js';
import { playTimeSpan } from './play-time.js';

export const profileVisibilities = ['public', 'friends', 'private'] as const;
export type ProfileVisibility = typeof profileVisibilities[number];
type Profile = { profileId: string; displayName: string | null };
type ProfileGame = { gameId: string; title: string; milliseconds: number; lastPlayedAtMs: number };
export type PublicProfile = Profile & { playTimeMilliseconds?: number; activity?: PublicActivity; games?: ProfileGame[]; customization?: Customization; memberSince: string; social?: unknown; relationship?: unknown };
export type AccountProfile = Profile & { visibility: ProfileVisibility };
export type ProfilePatch = Partial<Pick<AccountProfile, 'displayName' | 'visibility'>>;

type IdentityKey = Pick<AccountIdentity, 'issuer' | 'subject'>;
const profileFields = 'profile_id AS "profileId", display_name AS "displayName", visibility';

export async function readAccount(pool: Pool, identity: IdentityKey): Promise<AccountProfile | null> {
  const { rows } = await pool.query<AccountProfile>(`SELECT ${profileFields}
    FROM accounts WHERE issuer = $1 AND subject = $2`, [identity.issuer, identity.subject]);
  return rows[0] ?? null;
}

export async function provisionAccount(pool: Pool, identity: IdentityKey): Promise<AccountProfile | null> {
  const { rows } = await pool.query<AccountProfile>(`INSERT INTO accounts (issuer, subject, visibility) VALUES ($1, $2, 'private')
    ON CONFLICT (issuer, subject) DO NOTHING RETURNING ${profileFields}`, [identity.issuer, identity.subject]);
  return rows[0] ?? readAccount(pool, identity);
}

export async function updateOwnProfile(pool: Pool, identity: IdentityKey, patch: ProfilePatch): Promise<AccountProfile | null> {
  const { rows } = await pool.query<AccountProfile>(`UPDATE accounts
    SET display_name = CASE WHEN $3::boolean THEN $4::text ELSE display_name END,
        visibility = COALESCE($5::text, visibility)
    WHERE issuer = $1 AND subject = $2 RETURNING ${profileFields}`,
  [identity.issuer, identity.subject, patch.displayName !== undefined, patch.displayName ?? null, patch.visibility ?? null]);
  return rows[0] ?? null;
}

export async function readPublicProfile(pool: Pool, profileId: string, viewer?: IdentityKey): Promise<PublicProfile | null> {
  const { rows } = await pool.query<Profile & { playTimeMilliseconds: string | null; activity: PublicActivity | null; games: ProfileGame[] | null; customization: Customization | null; memberSince: Date; social: unknown; relationship: unknown }>(`
    WITH viewer AS (
      SELECT profile_id FROM accounts WHERE issuer = $2 AND subject = $3
    )
    SELECT account.profile_id AS "profileId", account.display_name AS "displayName",
      account.created_at AS "memberSince",
      CASE WHEN custom.profile_id IS NOT NULL THEN jsonb_build_object(
        'summary', custom.summary, 'theme', custom.theme, 'favoriteGenres', custom.favorite_genres,
        'showFriends', custom.show_friends, 'avatar', custom.avatar, 'cover', custom.cover
      ) END AS customization,
      CASE WHEN custom.show_friends THEN jsonb_build_object(
        'friendCount', (SELECT count(*)::int FROM account_relationships AS link
          WHERE link.accepted AND account.profile_id IN (link.low_profile_id, link.high_profile_id)),
        'friends', (SELECT COALESCE(jsonb_agg(peers ORDER BY peers."displayName", peers."profileId"), '[]'::jsonb) FROM (
          SELECT peer.profile_id AS "profileId", peer.display_name AS "displayName"
          FROM account_relationships AS link JOIN accounts AS peer
            ON peer.profile_id = CASE WHEN link.low_profile_id = account.profile_id THEN link.high_profile_id ELSE link.low_profile_id END
          WHERE link.accepted AND account.profile_id IN (link.low_profile_id, link.high_profile_id)
            AND peer.visibility = 'public' AND NOT EXISTS (
              SELECT 1 FROM viewer JOIN account_blocks AS block
                ON (block.blocker_id = viewer.profile_id AND block.blocked_id = peer.profile_id)
                  OR (block.blocked_id = viewer.profile_id AND block.blocker_id = peer.profile_id)
            )
          ORDER BY peer.display_name, peer.profile_id LIMIT 12
        ) AS peers)
      ) END AS social,
      (SELECT jsonb_build_object('relation', CASE
          WHEN viewer.profile_id = account.profile_id THEN 'self'
          WHEN link.accepted THEN 'friend' WHEN link.requested_by = viewer.profile_id THEN 'outgoing'
          WHEN link.id IS NOT NULL THEN 'incoming' ELSE 'none' END,
          'relationshipId', link.id)
        FROM viewer LEFT JOIN account_relationships AS link
          ON link.low_profile_id = LEAST(account.profile_id, viewer.profile_id)
            AND link.high_profile_id = GREATEST(account.profile_id, viewer.profile_id)
      ) AS relationship,
      CASE WHEN account.share_play_time THEN (
        SELECT COALESCE(sum(upper(part) - lower(part)), 0)::text
        FROM unnest((
          SELECT range_agg(${playTimeSpan})
          FROM play_time_intervals AS play WHERE play.profile_id = account.profile_id
        )) AS part
      ) END AS "playTimeMilliseconds",
      CASE WHEN account.share_play_time THEN (
        SELECT COALESCE(jsonb_agg(recent ORDER BY recent."lastPlayedAtMs" DESC, recent."gameId"), '[]'::jsonb)
        FROM (
          SELECT game.id AS "gameId", game.title,
            (SELECT sum(upper(part) - lower(part)) FROM unnest(range_agg(${playTimeSpan})) AS part) AS milliseconds,
            max(play.started_at_ms + play.duration_ms) AS "lastPlayedAtMs"
          FROM play_time_intervals AS play
          JOIN catalog_games AS original ON original.id = play.game_id
          JOIN catalog_games AS game ON game.id = COALESCE(original.merged_into, original.id)
          WHERE play.profile_id = account.profile_id
          GROUP BY game.id, game.title
          ORDER BY "lastPlayedAtMs" DESC, game.id LIMIT 20
        ) AS recent
      ) END AS games,
      CASE WHEN account.share_launcher_activity THEN (
        ${profileActivitySql}
      ) END AS activity
    FROM accounts AS account LEFT JOIN profile_customizations AS custom ON custom.profile_id = account.profile_id
    WHERE account.profile_id = $1 AND (
      EXISTS (SELECT 1 FROM viewer WHERE viewer.profile_id = account.profile_id)
      OR account.visibility = 'public' OR (
        account.visibility = 'friends' AND EXISTS (
          SELECT 1 FROM viewer
          WHERE viewer.profile_id = account.profile_id OR EXISTS (
            SELECT 1 FROM account_relationships AS relationship
            WHERE relationship.low_profile_id = LEAST(account.profile_id, viewer.profile_id)
              AND relationship.high_profile_id = GREATEST(account.profile_id, viewer.profile_id)
              AND relationship.accepted
          )
        )
      )
    ) AND NOT EXISTS (
      SELECT 1 FROM viewer JOIN account_blocks AS block
        ON (block.blocker_id = viewer.profile_id AND block.blocked_id = account.profile_id)
          OR (block.blocked_id = viewer.profile_id AND block.blocker_id = account.profile_id)
    )
  `, [profileId, viewer?.issuer ?? null, viewer?.subject ?? null]);
  const profile = rows[0];
  if (!profile) return null;
  const { playTimeMilliseconds, activity, games, customization, memberSince, social, relationship, ...base } = profile;
  return {
    ...base,
    memberSince: memberSince.toISOString(),
    ...(customization === null ? {} : { customization }),
    ...(social === null ? {} : { social }),
    ...(relationship === null ? {} : { relationship }),
    ...(playTimeMilliseconds === null ? {} : { playTimeMilliseconds: Number(playTimeMilliseconds) }),
    ...(activity === null ? {} : { activity }),
    ...(games === null ? {} : { games }),
  };
}
