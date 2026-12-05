import type { Pool } from 'pg';
import { achievementPoints, achievementRewardVersion } from './reward-policy.js';

export type AchievementReference = { provider: string; externalGameId: string; externalAchievementId: string };
export type AchievementMapping = { id: string; gameId: string; title: string; references: AchievementReference[] };
export type VerifiedUnlock = AchievementReference & {
  subject: string;
  evidenceId: string;
  unlockedAt: string;
  rarityPercent: number;
};

const pageSize = 25;

export async function registerWalletAchievement(pool: Pool, mapping: AchievementMapping) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query(`
      INSERT INTO wallet_achievements (id, game_id, title) VALUES ($1, $2, $3) ON CONFLICT (id) DO NOTHING
    `, [mapping.id, mapping.gameId, mapping.title]);
    const { rows: [canonical] } = await client.query(`
      SELECT game_id, title FROM wallet_achievements WHERE id = $1
    `, [mapping.id]);
    if (canonical?.game_id !== mapping.gameId || canonical.title !== mapping.title)
      throw new Error('Conflicting canonical achievement');
    for (const reference of mapping.references) {
      const { rowCount } = await client.query(`
        INSERT INTO wallet_achievement_references (provider, external_game_id, external_achievement_id, achievement_id)
        VALUES ($1, $2, $3, $4)
        ON CONFLICT (provider, external_game_id, external_achievement_id) DO UPDATE
          SET achievement_id = EXCLUDED.achievement_id
          WHERE wallet_achievement_references.achievement_id = EXCLUDED.achievement_id
      `, [reference.provider, reference.externalGameId, reference.externalAchievementId, mapping.id]);
      if (rowCount !== 1) throw new Error('Conflicting achievement reference');
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

export async function linkVerifiedWalletAccount(pool: Pool, profileId: string, provider: string, subject: string) {
  const { rowCount } = await pool.query(`
    WITH owner AS MATERIALIZED (SELECT id FROM accounts WHERE profile_id = $1 FOR KEY SHARE)
    INSERT INTO wallet_verified_accounts (provider, subject, account_id)
    SELECT $2, $3, id FROM owner
    ON CONFLICT (provider, subject) DO UPDATE SET account_id = EXCLUDED.account_id
      WHERE wallet_verified_accounts.account_id = EXCLUDED.account_id
  `, [profileId, provider, subject]);
  return rowCount === 1;
}

export async function recordVerifiedUnlock(pool: Pool, unlock: VerifiedUnlock) {
  const delta = achievementPoints(unlock.rarityPercent);
  const { rows: [result] } = await pool.query<{ eligible: boolean; entryId: string | null }>(`
    WITH owner AS MATERIALIZED (
      SELECT owner.id FROM accounts AS owner JOIN wallet_verified_accounts AS linked ON linked.account_id = owner.id
      WHERE linked.provider = $1 AND linked.subject = $2 FOR KEY SHARE OF owner
    ), eligible AS MATERIALIZED (
      SELECT account.account_id, reference.achievement_id
      FROM wallet_verified_accounts AS account JOIN owner ON owner.id = account.account_id
      JOIN wallet_achievement_references AS reference ON reference.provider = account.provider
      WHERE account.provider = $1 AND account.subject = $2
        AND reference.external_game_id = $3 AND reference.external_achievement_id = $4
        AND account.linked_at <= $6::timestamptz
        AND $6::timestamptz <= statement_timestamp()
      FOR KEY SHARE OF account
    ), award AS (
      INSERT INTO wallet_ledger
        (account_id, achievement_id, delta, provider, evidence_id, unlocked_at, rarity_percent, policy_version)
      SELECT eligible.account_id, eligible.achievement_id, $7, $1, $5, $6, $8, $9 FROM eligible
      ON CONFLICT DO NOTHING RETURNING id
    )
    SELECT EXISTS (SELECT 1 FROM eligible) AS eligible, (SELECT id::text FROM award) AS "entryId"
  `, [unlock.provider, unlock.subject, unlock.externalGameId, unlock.externalAchievementId,
    unlock.evidenceId, unlock.unlockedAt, delta, unlock.rarityPercent, achievementRewardVersion]);
  if (!result.eligible) return { status: 'ineligible' };
  return result.entryId ? { status: 'awarded', entryId: result.entryId } : { status: 'already_recorded' };
}

export async function reverseWalletAward(pool: Pool, awardId: string, operator: string, reason: string) {
  const { rows: [entry] } = await pool.query<{ id: string }>(`
    INSERT INTO wallet_ledger
      (account_id, achievement_id, delta, provider, evidence_id, unlocked_at, rarity_percent,
        policy_version, reverses_id, operator_id, reason)
    SELECT account_id, achievement_id, -delta, provider, evidence_id, unlocked_at, rarity_percent,
      policy_version, id, $2, $3
    FROM wallet_ledger WHERE id = $1 AND reverses_id IS NULL
    ON CONFLICT DO NOTHING RETURNING id::text
  `, [awardId, operator, reason]);
  return entry?.id ?? null;
}

export async function readAchievementWallet(pool: Pool, profileId: string, before?: string) {
  const { rows: [wallet] } = await pool.query<{ balance: string; entries: { id: string }[] }>(`
    SELECT
      (SELECT COALESCE(sum(delta), 0)::text FROM wallet_ledger WHERE account_id = account.id) AS balance,
      COALESCE((
        SELECT json_agg(json_build_object(
          'id', recent.id::text, 'delta', recent.delta, 'recordedAt', recent.recorded_at,
          'achievement', achievement.title, 'game', game.title,
          'reversesId', recent.reverses_id::text, 'policyVersion', recent.policy_version
        ) ORDER BY recent.id DESC)
        FROM (
          SELECT * FROM wallet_ledger
          WHERE account_id = account.id AND ($2::bigint IS NULL OR id < $2)
          ORDER BY id DESC LIMIT $3
        ) AS recent
        JOIN wallet_achievements AS achievement ON achievement.id = recent.achievement_id
        JOIN catalog_games AS game ON game.id = achievement.game_id
      ), '[]'::json) AS entries
    FROM accounts AS account WHERE profile_id = $1
  `, [profileId, before ?? null, pageSize + 1]);
  if (!wallet) return null;
  const entries = wallet.entries.slice(0, pageSize);
  return { balance: wallet.balance, entries, nextBefore: wallet.entries.length > pageSize ? entries[pageSize - 1].id : null };
}
