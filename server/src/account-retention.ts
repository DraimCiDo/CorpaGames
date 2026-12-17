import type { Pool } from 'pg';

export const accountRetentionLock = 319240014;

export function configuredRetentionPolicy(env: NodeJS.ProcessEnv) {
  const value = env.ACCOUNT_MESSAGE_RETENTION_DAYS || '365';
  if (!/^[1-9][0-9]{0,3}$/.test(value) || Number(value) > 3650)
    throw new Error('ACCOUNT_MESSAGE_RETENTION_DAYS must be between 1 and 3650');
  return {
    messageDays: Number(value),
    resolvedReportDays: Number(value),
    pendingReports: 'until_review_or_account_deletion',
    accountData: 'until_account_deletion',
    cloudVersions: 'within_quota_until_deleted',
    cloudCleanupGraceSeconds: 300,
    anonymousDownloadCounters: 'until_service_reset',
  } as const;
}
export type RetentionPolicy = ReturnType<typeof configuredRetentionPolicy>;

const uuid = (name: string) => ({ name, type: 'uuid' });
const datasets = [
  { name: 'lobbies', table: 'game_lobbies', keys: [uuid('id')], order: 'expires_at, id',
    where: 'entry.expires_at <= statement_timestamp()' },
  { name: 'sessions', table: 'account_sessions', keys: [uuid('id')], order: 'expires_at, id',
    where: 'entry.expires_at <= statement_timestamp()' },
  { name: 'emailCodes', table: 'account_email_challenges', keys: [uuid('account_id'), { name: 'purpose', type: 'text' }],
    order: 'expires_at, account_id, purpose', where: 'entry.expires_at <= statement_timestamp()' },
  { name: 'contactTransfers', table: 'legacy_contact_transfers', keys: [uuid('issuer_id')], order: 'expires_at, issuer_id',
    where: 'entry.expires_at <= statement_timestamp()' },
  { name: 'messages', table: 'direct_messages', keys: [{ name: 'id', type: 'bigint' }], order: 'sent_at, id',
    where: `entry.sent_at <= statement_timestamp() - $DAYS::int * interval '1 day' AND NOT EXISTS (
      SELECT 1 FROM chat_message_reports AS report WHERE report.message_id = entry.id
        AND (report.resolution IS NULL OR report.resolved_at > statement_timestamp() - $DAYS::int * interval '1 day')
    )` },
  { name: 'resolvedProfileReports', table: 'account_profile_reports', keys: [uuid('id')], order: 'resolved_at, id',
    where: `entry.resolution IS NOT NULL AND entry.resolved_at <= statement_timestamp() - $DAYS::int * interval '1 day'` },
] as const;

export async function collectAccountData(pool: Pool, options: { apply?: boolean; batchSize?: number; policy?: RetentionPolicy } = {}) {
  const apply = options.apply ?? false;
  const batchSize = options.batchSize ?? 500;
  const policy = options.policy ?? configuredRetentionPolicy({});
  if (!Number.isInteger(batchSize) || batchSize < 1 || batchSize > 1000
    || !Number.isInteger(policy.messageDays) || policy.messageDays < 1 || policy.messageDays > 3650
    || policy.messageDays !== policy.resolvedReportDays) throw new Error('Invalid retention options');
  const client = await pool.connect();
  try {
    await client.query(apply ? 'BEGIN' : 'BEGIN READ ONLY');
    const lock = await client.query<{ locked: boolean }>('SELECT pg_try_advisory_xact_lock($1) AS locked', [accountRetentionLock]);
    if (!lock.rows[0].locked) { await client.query('COMMIT'); return { status: 'busy', applied: false } as const; }
    const candidates: Record<string, number> = {};
    const deleted: Record<string, number> = {};
    for (const dataset of datasets) {
      const usesDays = dataset.where.includes('$DAYS');
      const selected = await client.query(`SELECT ${dataset.keys.map(key => `entry.${key.name}`).join(', ')}
        FROM ${dataset.table} AS entry WHERE ${dataset.where.replaceAll('$DAYS', '$2')}
        ORDER BY ${dataset.order} LIMIT $1 ${apply ? 'FOR UPDATE SKIP LOCKED' : ''}`,
      usesDays ? [batchSize, policy.messageDays] : [batchSize]);
      candidates[dataset.name] = selected.rows.length;
      deleted[dataset.name] = 0;
      if (!apply || !selected.rows.length) continue;
      const values: unknown[] = usesDays ? [policy.messageDays] : [];
      const placeholders = selected.rows.map(row => '(' + dataset.keys.map(key => {
        values.push(row[key.name]);
        return `$${values.length}::${key.type}`;
      }).join(', ') + ')').join(', ');
      // A fresh statement snapshot rechecks moderation and expiry after locks
      // were acquired. A report committed during selection must be preserved.
      const result = await client.query(`DELETE FROM ${dataset.table} AS entry
        WHERE (${dataset.keys.map(key => `entry.${key.name}`).join(', ')}) IN (VALUES ${placeholders})
          AND (${dataset.where.replaceAll('$DAYS', '$1')})`, values);
      deleted[dataset.name] = result.rowCount ?? 0;
    }
    await client.query('COMMIT');
    return { status: 'complete', applied: apply, batchSize, policy, candidates, deleted } as const;
  } catch (error) { await client.query('ROLLBACK'); throw error; }
  finally { client.release(); }
}
