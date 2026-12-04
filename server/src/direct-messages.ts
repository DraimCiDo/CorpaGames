import type { Pool, PoolClient } from 'pg';

type Pair = [string, string];
type Message = { id: string; senderId: string; clientId: string; body: string; sentAt: string };
export type MessageDraft = Pick<Message, 'clientId' | 'body'>;
export type MessagePage = { before?: string; after?: string; limit?: number };

const messageFields = `id::text, sender_id AS "senderId", client_id AS "clientId",
  body, to_char(sent_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS.MS"Z"') AS "sentAt"`;

async function withConversation<T>(pool: Pool, owner: string, peer: string,
  operation: (client: PoolClient, pair: Pair) => Promise<T>,
): Promise<T | null> {
  if (owner === peer) return null;
  const pair: Pair = owner < peer ? [owner, peer] : [peer, owner];
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // Match the lock order used by changeFriend so removal and blocking serialize with chat.
    await client.query('SELECT profile_id FROM accounts WHERE profile_id IN ($1, $2) ORDER BY profile_id FOR UPDATE', pair);
    const { rowCount } = await client.query(`
      SELECT 1 FROM account_relationships
      WHERE low_profile_id = $1 AND high_profile_id = $2 AND accepted
        AND NOT EXISTS (
          SELECT 1 FROM account_blocks
          WHERE (blocker_id = $1 AND blocked_id = $2) OR (blocker_id = $2 AND blocked_id = $1)
        )
    `, pair);
    const result = rowCount ? await operation(client, pair) : null;
    await client.query('COMMIT');
    return result;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

export function sendDirectMessage(pool: Pool, owner: string, peer: string, draft: MessageDraft) {
  return withConversation(pool, owner, peer, async (client, pair) => {
    const { rows: [prior] } = await client.query<Message & { sameConversation: boolean }>(`
      SELECT ${messageFields}, low_profile_id = $1 AND high_profile_id = $2 AS "sameConversation"
      FROM direct_messages WHERE sender_id = $3 AND client_id = $4
    `, [...pair, owner, draft.clientId]);
    if (prior) {
      if (!prior.sameConversation || prior.body !== draft.body) return { status: 'client_id_conflict' } as const;
      return { status: 'replayed', message: prior } as const;
    }

    const { rows: [account] } = await client.query<{ suspended: boolean }>(
      'SELECT chat_send_suspended_until > statement_timestamp() AS suspended FROM accounts WHERE profile_id = $1',
      [owner],
    );
    if (account.suspended) return { status: 'chat_suspended' } as const;

    const { rowCount } = await client.query(`
      SELECT 1 FROM direct_messages
      WHERE sender_id = $1 AND sent_at > statement_timestamp() - interval '1 minute'
      LIMIT 1 OFFSET 29
    `, [owner]);
    if (rowCount) return { status: 'rate_limited' } as const;

    const { rows: [message] } = await client.query<Message>(`
      INSERT INTO direct_messages (low_profile_id, high_profile_id, sender_id, client_id, body)
      VALUES ($1, $2, $3, $4, $5) RETURNING ${messageFields}
    `, [...pair, owner, draft.clientId, draft.body]);
    return { status: 'created', message } as const;
  });
}

export function readDirectMessages(pool: Pool, owner: string, peer: string, page: MessagePage) {
  return withConversation(pool, owner, peer, async (client, pair) => {
    const limit = page.limit ?? 50;
    const { rows: messages } = await client.query<Message>(`
      SELECT ${messageFields} FROM direct_messages
      WHERE low_profile_id = $1 AND high_profile_id = $2
        AND ($3::bigint IS NULL OR direct_messages.id < $3)
        AND ($4::bigint IS NULL OR direct_messages.id > $4)
      ORDER BY direct_messages.id ${page.after === undefined ? 'DESC' : 'ASC'}
      LIMIT $5
    `, [...pair, page.before, page.after, limit + 1]);
    const hasMore = messages.length > limit;
    if (hasMore) messages.pop();
    if (page.after === undefined) messages.reverse();

    const { rows: [state] } = await client.query<{ lastReadId: string; unread: number }>(`
      SELECT marker.id::text AS "lastReadId", (
        SELECT count(*)::int FROM direct_messages
        WHERE low_profile_id = $1 AND high_profile_id = $2 AND sender_id <> $3 AND id > marker.id
      ) AS unread
      FROM (SELECT COALESCE((
        SELECT last_read_id FROM direct_message_reads
        WHERE low_profile_id = $1 AND high_profile_id = $2 AND reader_id = $3
      ), 0) AS id) AS marker
    `, [...pair, owner]);
    return { messages, hasMore, ...state };
  });
}

export function markDirectMessagesRead(pool: Pool, owner: string, peer: string, through: string) {
  return withConversation(pool, owner, peer, async (client, pair) => {
    const { rowCount } = await client.query(`
      INSERT INTO direct_message_reads (low_profile_id, high_profile_id, reader_id, last_read_id)
      SELECT low_profile_id, high_profile_id, $3, id FROM direct_messages
      WHERE low_profile_id = $1 AND high_profile_id = $2 AND id = $4
      ON CONFLICT (low_profile_id, high_profile_id, reader_id) DO UPDATE
        SET last_read_id = GREATEST(direct_message_reads.last_read_id, EXCLUDED.last_read_id)
    `, [...pair, owner, through]);
    return rowCount ? 'ok' : 'unknown_message';
  });
}
