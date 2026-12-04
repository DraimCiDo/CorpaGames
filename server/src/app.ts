import { randomUUID } from 'node:crypto';
import swagger from '@fastify/swagger';
import fastify from 'fastify';
import type { FastifyServerOptions } from 'fastify';
import type { CatalogGame, GameReference } from './catalog.js';

const statusSchema = {
  type: 'object',
  required: ['status'],
  properties: { status: { type: 'string' } },
};

export async function buildApp({
  checkDatabase,
  resolveGame,
  logger = false,
}: {
  checkDatabase: () => Promise<void>;
  resolveGame: (reference: GameReference) => Promise<CatalogGame | null>;
  logger?: FastifyServerOptions['logger'];
}) {
  const app = fastify({ logger, genReqId: () => randomUUID() });

  await app.register(swagger, {
    openapi: { info: { title: 'CorpaGames API', version: '0.1.0' } },
  });

  app.addHook('onRequest', async (request, reply) => {
    reply.header('x-request-id', request.id);
  });

  app.get('/health/live', { schema: { response: { 200: statusSchema } } }, async () => ({ status: 'ok' }));

  app.get('/health/ready', {
    schema: { response: { 200: statusSchema, 503: statusSchema } },
  }, async (request, reply) => {
    try {
      await checkDatabase();
      return { status: 'ready' };
    } catch (error) {
      request.log.warn({ error: error instanceof Error ? error.name : 'Unknown' }, 'Database readiness check failed');
      return reply.code(503).send({ status: 'unavailable' });
    }
  });

  app.get<{
    Params: Pick<GameReference, 'namespace' | 'externalId'>;
    Querystring: Pick<GameReference, 'editionKey'>;
  }>('/v1/catalog/references/:namespace/:externalId', {
    schema: {
      params: {
        type: 'object',
        required: ['namespace', 'externalId'],
        properties: {
          namespace: { type: 'string', pattern: '^[a-z][a-z0-9_-]{0,31}$' },
          externalId: { type: 'string', minLength: 1, maxLength: 200 },
        },
      },
      querystring: { type: 'object', properties: { editionKey: { type: 'string', maxLength: 100 } } },
      response: {
        200: {
          type: 'object',
          required: ['id', 'title'],
          properties: { id: { type: 'string', format: 'uuid' }, title: { type: 'string' } },
        },
        404: statusSchema,
        503: statusSchema,
      },
    },
  }, async (request, reply) => {
    try {
      const game = await resolveGame({ ...request.params, ...request.query });
      return game ?? reply.code(404).send({ status: 'not_found' });
    } catch (error) {
      request.log.error({ error: error instanceof Error ? error.name : 'Unknown' }, 'Catalog lookup failed');
      return reply.code(503).send({ status: 'unavailable' });
    }
  });

  app.get('/openapi.json', { schema: { hide: true } }, async () => app.swagger());

  return app;
}
