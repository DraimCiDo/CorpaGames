import type { Pool } from 'pg';
import type { AccountIdentity } from './oidc.js';
import type { PublicActivity } from './profile-activity.js';
import { playTimeSpan } from './play-time.js';

export const profileVisibilities = ['public', 'friends', 'private'] as const;
export type ProfileVisibility = typeof profileVisibilities[number];
type Profile = { profileId: string; displayName: string | null };
export type PublicProfile = Profile & { playTimeMilliseconds?: number; activity?: PublicActivity };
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

export async function readPublicProfile(pool: Pool, profileId: string): Promise<PublicProfile | null> {
  const { rows } = await pool.query<Profile & { playTimeMilliseconds: string | null; activity: PublicActivity | null }>(`
    SELECT account.profile_id AS "profileId", account.display_name AS "displayName",
      CASE WHEN account.share_play_time THEN (
        SELECT COALESCE(sum(upper(part) - lower(part)), 0)::text
        FROM unnest((
          SELECT range_agg(${playTimeSpan})
          FROM play_time_intervals AS play WHERE play.profile_id = account.profile_id
        )) AS part
      ) END AS "playTimeMilliseconds",
      CASE WHEN account.share_launcher_activity THEN (
        SELECT jsonb_build_object('online', count(*) > 0, 'game', (
          array_agg(jsonb_build_object('id', game.id, 'title', game.title)
            ORDER BY presence.updated_at DESC, game.id) FILTER (WHERE game.id IS NOT NULL)
        )[1])
        FROM account_sessions AS session
        JOIN launcher_presence AS presence ON presence.session_hash = session.token_hash
        LEFT JOIN catalog_games AS original ON original.id = presence.game_id
        LEFT JOIN catalog_games AS game ON game.id = COALESCE(original.merged_into, original.id)
        WHERE session.account_id = account.id AND session.expires_at > now()
          AND presence.updated_at > now() - interval '90 seconds'
      ) END AS activity
    FROM accounts AS account WHERE account.profile_id = $1 AND account.visibility = 'public'
  `, [profileId]);
  const profile = rows[0];
  if (!profile) return null;
  const { playTimeMilliseconds, activity, ...base } = profile;
  return {
    ...base,
    ...(playTimeMilliseconds === null ? {} : { playTimeMilliseconds: Number(playTimeMilliseconds) }),
    ...(activity === null ? {} : { activity }),
  };
}
