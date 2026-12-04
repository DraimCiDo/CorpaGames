import type { FastifyInstance } from 'fastify';
import type { Pool } from 'pg';

export type DownloadEvent = { id: string; occurredAt: string };
export type DownloadAuthorization = 'authorized' | 'unauthenticated' | 'forbidden';

export interface DownloadEvents {
  authorize: (authorization: string | undefined) => Promise<DownloadAuthorization>;
  record: (events: DownloadEvent[]) => Promise<void>;
}

export async function recordDownloadCompletions(pool: Pool, events: DownloadEvent[]) {
  await pool.query(`INSERT INTO download_completions (id, occurred_at)
    SELECT id, occurred_at
    FROM unnest($1::uuid[], $2::timestamptz[]) WITH ORDINALITY AS batch(id, occurred_at, position)
    ORDER BY id, position
    ON CONFLICT (id) DO NOTHING`, [events.map(({ id }) => id), events.map(({ occurredAt }) => occurredAt)]);
}

export function registerDownloadEvents(app: FastifyInstance, downloads: DownloadEvents) {
  app.post<{ Body: { events: DownloadEvent[] } }>('/v1/download-completions', {
    bodyLimit: 16_384,
    onRequest: async (request, reply) => {
      const authorization = await downloads.authorize(request.headers.authorization);
      if (authorization === 'unauthenticated') {
        return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
      }
      if (authorization === 'forbidden') {
        return reply.code(403).send({ status: 'forbidden' });
      }
    },
    schema: {
      security: [{ platformBearer: [] }],
      body: {
        type: 'object',
        required: ['events'],
        additionalProperties: false,
        properties: {
          events: {
            type: 'array', minItems: 1, maxItems: 100,
            items: {
              type: 'object',
              required: ['id', 'occurredAt'],
              additionalProperties: false,
              properties: {
                id: { type: 'string', format: 'uuid' },
                occurredAt: { type: 'string', format: 'date-time', maxLength: 40 },
              },
            },
          },
        },
      },
      response: { 204: { type: 'null' } },
    },
  }, async (request, reply) => {
    try {
      await downloads.record(request.body.events);
      return reply.code(204).send();
    } catch (error) {
      request.log.error({ error: error instanceof Error ? error.name : 'Unknown' }, 'Download event delivery failed');
      return reply.code(503).send({ status: 'unavailable' });
    }
  });
}
