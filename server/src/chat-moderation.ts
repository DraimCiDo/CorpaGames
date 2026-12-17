import type { Pool, PoolClient } from 'pg';

export const reportReasons = ['harassment', 'spam', 'other'] as const;
export type ReportReason = typeof reportReasons[number];

export const reportBudgetSql = `
  SELECT (
    (SELECT count(*) FROM chat_message_reports WHERE reporter_id = $1 AND created_at > statement_timestamp() - interval '24 hours')
    + (SELECT count(*) FROM account_profile_reports WHERE reporter_id = $1 AND created_at > statement_timestamp() - interval '24 hours')
  ) < 10
`;

export async function withReportBudget<T>(pool: Pool, reporter: string, operation: (client: PoolClient) => Promise<T>) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    await client.query('SELECT profile_id FROM accounts WHERE profile_id = $1 FOR UPDATE', [reporter]);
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

export function reportChatMessage(pool: Pool, reporter: string, messageId: string, reason: ReportReason) {
  return withReportBudget(pool, reporter, async (client) => {
    const { rows: [result] } = await client.query<{ status: string }>(
      `WITH eligible AS (
        SELECT id FROM direct_messages
        WHERE id = $2 AND $1 IN (low_profile_id, high_profile_id) AND sender_id <> $1
      ), inserted AS (
        INSERT INTO chat_message_reports (message_id, reporter_id, reason)
        SELECT eligible.id, $1, $3 FROM eligible WHERE (${reportBudgetSql})
        ON CONFLICT (message_id) DO NOTHING RETURNING message_id
      )
      SELECT CASE
        WHEN NOT EXISTS (SELECT 1 FROM eligible) THEN 'not_found'
        WHEN EXISTS (SELECT 1 FROM inserted) OR EXISTS (
          SELECT 1 FROM chat_message_reports WHERE message_id = $2 AND reporter_id = $1
        ) THEN 'ok'
        ELSE 'rate_limited'
      END AS status`, [reporter, messageId, reason],
    );
    return result.status;
  });
}

export async function listChatReports(pool: Pool) {
  const { rows } = await pool.query(
    'SELECT message_id, reporter_id, reason, created_at FROM chat_message_reports WHERE resolution IS NULL ORDER BY created_at, message_id LIMIT 100',
  );
  return rows;
}

export async function readChatReport(pool: Pool, messageId: string) {
  const { rows } = await pool.query(
    'SELECT report.*, message.sender_id, message.body, message.sent_at FROM chat_message_reports AS report JOIN direct_messages AS message ON message.id = report.message_id WHERE report.message_id = $1',
    [messageId],
  );
  return rows[0] ?? null;
}

export async function resolveChatReport(pool: Pool, messageId: string, operator: string, suspensionDays?: number) {
  const { rows } = await pool.query(
    `WITH resolved AS (
      UPDATE chat_message_reports
      SET resolution = CASE WHEN $3::integer IS NULL THEN 'dismiss' ELSE 'suspend' END,
        resolved_at = statement_timestamp(), resolved_by = $2,
        suspension_until = statement_timestamp() + $3 * interval '1 day'
      WHERE message_id = $1 AND resolution IS NULL
      RETURNING *
    ), applied AS (
      UPDATE accounts SET chat_send_suspended_until = GREATEST(chat_send_suspended_until, resolved.suspension_until)
      FROM resolved JOIN direct_messages AS message ON message.id = resolved.message_id
      WHERE accounts.profile_id = message.sender_id AND resolved.resolution = 'suspend'
    )
    SELECT * FROM resolved`, [messageId, operator, suspensionDays ?? null],
  );
  return rows[0] ?? null;
}
