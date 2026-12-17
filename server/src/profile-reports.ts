import type { Pool } from 'pg';
import type { ReportReason } from './chat-moderation.js';
import { reportBudgetSql, withReportBudget } from './chat-moderation.js';

export function reportAccountProfile(pool: Pool, owner: string, target: string, clientId: string, reason: ReportReason) {
  return withReportBudget(pool, owner, async (client) => {
    const { rows: [result] } = await client.query<{ status: 'ok' | 'not_found' | 'rate_limited' | 'conflict' }>(
      `WITH existing AS (
        SELECT target_id, reason FROM account_profile_reports WHERE reporter_id = $1 AND client_id = $3
      ), eligible AS (
        SELECT profile_id, display_name FROM accounts
        WHERE profile_id = $2 AND profile_id <> $1 AND (
          visibility = 'public'
          OR EXISTS (
            SELECT 1 FROM account_relationships
            WHERE low_profile_id = LEAST($1::uuid, $2::uuid) AND high_profile_id = GREATEST($1::uuid, $2::uuid)
          )
          OR EXISTS (
            SELECT 1 FROM account_blocks WHERE blocker_id = $1 AND blocked_id = $2
          )
        )
      ), pending AS (
        SELECT 1 FROM account_profile_reports WHERE reporter_id = $1 AND target_id = $2 AND resolution IS NULL
      ), inserted AS (
        INSERT INTO account_profile_reports (reporter_id, target_id, client_id, reason, display_name)
        SELECT $1, profile_id, $3, $4, display_name FROM eligible
        WHERE NOT EXISTS (SELECT 1 FROM existing) AND NOT EXISTS (SELECT 1 FROM pending)
          AND (${reportBudgetSql})
        ON CONFLICT DO NOTHING RETURNING id
      )
      SELECT CASE
        WHEN EXISTS (SELECT 1 FROM existing WHERE target_id = $2 AND reason = $4) THEN 'ok'
        WHEN EXISTS (SELECT 1 FROM existing) THEN 'conflict'
        WHEN NOT EXISTS (SELECT 1 FROM eligible) THEN 'not_found'
        WHEN EXISTS (SELECT 1 FROM inserted) OR EXISTS (SELECT 1 FROM pending) THEN 'ok'
        ELSE 'rate_limited'
      END AS status`, [owner, target, clientId, reason],
    );
    return result.status;
  });
}

export async function listProfileReports(pool: Pool) {
  const { rows } = await pool.query(
    'SELECT id, reporter_id, target_id, reason, created_at FROM account_profile_reports WHERE resolution IS NULL ORDER BY created_at, id LIMIT 100',
  );
  return rows;
}

export async function readProfileReport(pool: Pool, id: string) {
  const { rows } = await pool.query('SELECT * FROM account_profile_reports WHERE id = $1', [id]);
  return rows[0] ?? null;
}

export async function resolveProfileReport(pool: Pool, id: string, operator: string, suspensionDays?: number) {
  const { rows } = await pool.query(
    `WITH resolved AS (
      UPDATE account_profile_reports
      SET resolution = CASE WHEN $3::integer IS NULL THEN 'dismiss' ELSE 'suspend' END,
        resolved_at = statement_timestamp(), resolved_by = $2,
        suspension_until = statement_timestamp() + $3 * interval '1 day'
      WHERE id = $1 AND resolution IS NULL
      RETURNING *
    ), applied AS (
      UPDATE accounts SET chat_send_suspended_until = GREATEST(chat_send_suspended_until, resolved.suspension_until)
      FROM resolved
      WHERE accounts.profile_id = resolved.target_id AND resolved.resolution = 'suspend'
    )
    SELECT * FROM resolved`, [id, operator, suspensionDays ?? null],
  );
  return rows[0] ?? null;
}
