import { randomUUID } from 'node:crypto';
import swagger from '@fastify/swagger';
import fastify from 'fastify';
import type { FastifyServerOptions } from 'fastify';

const statusSchema = {
  type: 'object',
  required: ['status'],
  properties: { status: { type: 'string' } },
};

export async function buildApp({
  checkDatabase,
  logger = false,
}: {
  checkDatabase: () => Promise<void>;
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

  app.get('/openapi.json', { schema: { hide: true } }, async () => app.swagger());

  return app;
}
