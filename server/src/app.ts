import { randomUUID } from 'node:crypto';
import { configuredRetentionPolicy } from './account-retention.js';
import type { RetentionPolicy } from './account-retention.js';
import swagger from '@fastify/swagger';
import rateLimit from '@fastify/rate-limit';
import websocket from '@fastify/websocket';
import fastify from 'fastify';
import type { FastifyReply, FastifyRequest, FastifyServerOptions } from 'fastify';
import type { Pool } from 'pg';
import type { SendAccountEmail } from './account-email.js';
import { registerNativeAuth } from './native-auth-routes.js';
import { registerChatNotifications } from './chat-notifications.js';
import { registerPlatformMetrics } from './platform-metrics.js';
import { registerAccounts } from './account-routes.js';
import type { AccountAuthenticator } from './oidc.js';
import type { CatalogGame, GameReference } from './catalog.js';
import { registerDownloadEvents } from './download-events.js';
import type { DownloadEvents } from './download-events.js';
import { registerSteamAchievements } from './steam-achievements.js';
import type { createSteamAchievementCatalog } from './steam-achievements.js';
import type { createSteamRarityLookup } from './steam-rarity.js';
import type { SaveStorage } from './cloud-save-storage.js';
import { registerSaveProfiles } from './cloud-save-profiles.js';
import type { SaveProfileCatalog } from './cloud-save-profiles.js';

const gameSchema = {
  type: 'object',
  required: ['id', 'title'],
  properties: { id: { type: 'string', format: 'uuid' }, title: { type: 'string' } },
};

const statusSchema = {
  type: 'object',
  required: ['status'],
  properties: { status: { type: 'string' } },
};

export async function buildApp({
  checkDatabase,
  resolveGame,
  resolveGameById,
  downloads,
  accounts,
  nativeAuthPool,
  sendAccountEmail,
  steamAchievements,
  steamRarity,
  saveStorage,
  saveProfiles,
  retentionPolicy = configuredRetentionPolicy({}),
  logger = false,
  trustProxy = false,
}: {
  checkDatabase: () => Promise<void>;
  resolveGame: (reference: GameReference) => Promise<CatalogGame | null>;
  resolveGameById: (gameId: string) => Promise<CatalogGame | null>;
  downloads?: DownloadEvents;
  accounts?: { pool: Pool; authenticate: AccountAuthenticator };
  nativeAuthPool?: Pool;
  sendAccountEmail?: SendAccountEmail;
  steamAchievements?: ReturnType<typeof createSteamAchievementCatalog>;
  steamRarity?: ReturnType<typeof createSteamRarityLookup>;
  saveStorage?: SaveStorage;
  saveProfiles?: SaveProfileCatalog;
  retentionPolicy?: RetentionPolicy;
  logger?: FastifyServerOptions['logger'];
  trustProxy?: FastifyServerOptions['trustProxy'];
}) {
  const app = fastify({ logger, trustProxy, genReqId: () => randomUUID() });

  if (accounts || nativeAuthPool) await app.register(rateLimit, { global: false });
  if (accounts) await app.register(websocket, { options: { maxPayload: 256 } });

  await app.register(swagger, {
    openapi: {
      info: { title: 'CorpaGames API', version: '0.1.0' },
      components: downloads || accounts || nativeAuthPool ? { securitySchemes: { platformBearer: { type: 'http', scheme: 'bearer' } } } : undefined,
    },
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
      response: { 200: gameSchema, 404: statusSchema, 503: statusSchema },
    },
  }, async (request, reply) => {
    return sendGameLookup(request, reply, () => resolveGame({ ...request.params, ...request.query }));
  });

  app.get<{ Params: { gameId: string } }>('/v1/catalog/games/:gameId', {
    schema: {
      params: { type: 'object', required: ['gameId'], properties: { gameId: { type: 'string', format: 'uuid' } } },
      response: { 200: gameSchema, 404: statusSchema, 503: statusSchema },
    },
  }, async (request, reply) => sendGameLookup(request, reply, () => resolveGameById(request.params.gameId)));

  if (downloads) registerDownloadEvents(app, downloads);
  if (steamAchievements) registerSteamAchievements(app, steamAchievements, steamRarity);
  if (saveProfiles) registerSaveProfiles(app, saveProfiles);
  if (nativeAuthPool) await app.register((local) => registerNativeAuth(local, nativeAuthPool, sendAccountEmail));
  if (accounts) {
    const notify = registerChatNotifications(app, accounts.pool, accounts.authenticate);
    registerAccounts(app, accounts.pool, accounts.authenticate, notify.chat, notify.lobbies, notify.rooms, saveStorage);
    registerPlatformMetrics(app, accounts.pool);
  }

  app.get('/v1/retention-policy', { schema: { response: { 200: {
    type: 'object', required: Object.keys(configuredRetentionPolicy({})), properties: {
      messageDays: { type: 'integer', minimum: 1, maximum: 3650 },
      resolvedReportDays: { type: 'integer', minimum: 1, maximum: 3650 },
      pendingReports: { type: 'string', const: 'until_review_or_account_deletion' },
      accountData: { type: 'string', const: 'until_account_deletion' },
      cloudVersions: { type: 'string', const: 'within_quota_until_deleted' },
      cloudCleanupGraceSeconds: { type: 'integer', const: 300 },
      anonymousDownloadCounters: { type: 'string', const: 'until_service_reset' },
    },
  } } } }, async (_request, reply) => {
    reply.header('cache-control', 'no-store');
    return retentionPolicy;
  });

  app.get('/openapi.json', { schema: { hide: true } }, async () => app.swagger());

  return app;
}

async function sendGameLookup(request: FastifyRequest, reply: FastifyReply, lookup: () => Promise<CatalogGame | null>) {
  try {
    const game = await lookup();
    return game ?? reply.code(404).send({ status: 'not_found' });
  } catch (error) {
    request.log.error({ error: error instanceof Error ? error.name : 'Unknown' }, 'Catalog lookup failed');
    return reply.code(503).send({ status: 'unavailable' });
  }
}
