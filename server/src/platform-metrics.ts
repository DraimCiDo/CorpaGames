import type { FastifyInstance } from 'fastify';
import type { Pool } from 'pg';
import { playTimeSpan } from './play-time.js';

type Snapshot = {
  startedAt: Date;
  updatedAt: Date;
  online: string;
  accounts: string;
  playTimeMilliseconds: string;
  downloads: string;
};

const cacheSeconds = 15;

async function readMetrics(pool: Pool) {
  const { rows: [snapshot] } = await pool.query<Snapshot>(`
    WITH account_spans AS (
      SELECT range_agg(${playTimeSpan}) AS spans
      FROM play_time_intervals AS play
      GROUP BY play.profile_id
    )
    SELECT epoch.started_at AS "startedAt", statement_timestamp() AS "updatedAt",
      (SELECT count(DISTINCT session.account_id)
       FROM launcher_presence AS presence
       JOIN account_sessions AS session ON session.token_hash = presence.session_hash
       WHERE session.expires_at > statement_timestamp()
         AND presence.updated_at > statement_timestamp() - interval '90 seconds') AS online,
      (SELECT count(*) FROM accounts) AS accounts,
      (SELECT COALESCE(sum(upper(span) - lower(span)), 0)
       FROM account_spans CROSS JOIN LATERAL unnest(account_spans.spans) AS span) AS "playTimeMilliseconds",
      (SELECT count(*) FROM download_completions) AS downloads
    FROM platform_metrics_epoch AS epoch WHERE epoch.singleton
  `);
  return {
    startedAt: snapshot.startedAt.toISOString(),
    updatedAt: snapshot.updatedAt.toISOString(),
    online: Number(snapshot.online),
    accounts: Number(snapshot.accounts),
    playTimeMilliseconds: Number(snapshot.playTimeMilliseconds),
    downloads: Number(snapshot.downloads),
  };
}

export function registerPlatformMetrics(app: FastifyInstance, pool: Pool, clock = () => performance.now()) {
  let snapshot: Awaited<ReturnType<typeof readMetrics>> | undefined;
  let expiresAt = 0;
  let refreshing: ReturnType<typeof readMetrics> | undefined;
  const count = { type: 'integer', minimum: 0 };
  const date = { type: 'string', format: 'date-time' };

  app.get('/v1/platform-metrics', { schema: { response: { 200: {
    type: 'object',
    required: ['startedAt', 'updatedAt', 'online', 'accounts', 'playTimeMilliseconds', 'downloads'],
    properties: { startedAt: date, updatedAt: date, online: count, accounts: count, playTimeMilliseconds: count, downloads: count },
  }, 503: { type: 'object', properties: { status: { type: 'string' } } } } } }, async (request, reply) => {
    try {
      if (!snapshot || clock() >= expiresAt) {
        refreshing ??= readMetrics(pool).then((next) => {
          snapshot = next;
          expiresAt = clock() + cacheSeconds * 1000;
          return next;
        }).finally(() => { refreshing = undefined; });
        await refreshing;
      }
      return reply.header('cache-control', 'no-store').send(snapshot);
    } catch (error) {
      request.log.warn({ error: error instanceof Error ? error.name : 'Unknown' }, 'Platform metrics unavailable');
      return reply.header('cache-control', 'no-store').code(503).send({ status: 'unavailable' });
    }
  });
}
