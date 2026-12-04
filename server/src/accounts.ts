import type { Pool } from 'pg';
import type { AccountIdentity } from './oidc.js';

export const profileVisibilities = ['public', 'friends', 'private'] as const;
export type ProfileVisibility = typeof profileVisibilities[number];
export type PublicProfile = { profileId: string; displayName: string | null };
export type AccountProfile = PublicProfile & { visibility: ProfileVisibility };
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
  const { rows } = await pool.query<PublicProfile>(`SELECT profile_id AS "profileId", display_name AS "displayName"
    FROM accounts WHERE profile_id = $1 AND visibility = 'public'`, [profileId]);
  return rows[0] ?? null;
}
