import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import { profileVisibilities, provisionAccount, readAccount, readPublicProfile, updateOwnProfile } from './accounts.js';
import type { ProfilePatch } from './accounts.js';
import type { AccountAuthenticator, AccountIdentity } from './oidc.js';
import { playTimeIntervalSchema, playTimeSummarySchema, readPlayTime, recordPlayTime } from './play-time.js';
import type { PlayTimeInterval } from './play-time.js';
import { nativeSessionHash } from './native-auth.js';
import { readActivityVisibility, refreshLauncherPresence, updateActivityVisibility } from './profile-activity.js';
import type { ActivityVisibility } from './profile-activity.js';

const displayName = { type: 'string', nullable: true, minLength: 1, maxLength: 64 };
const visibility = { type: 'string', enum: profileVisibilities };
const publicProfileFields = { profileId: { type: 'string', format: 'uuid' }, displayName };
const gameId = { type: 'string', format: 'uuid' };
const publicProfileSchema = {
  type: 'object', required: ['profileId', 'displayName'], properties: {
    ...publicProfileFields,
    playTimeMilliseconds: { type: 'integer', minimum: 0 },
    activity: {
      type: 'object', required: ['online', 'game'], properties: {
        online: { type: 'boolean' },
        game: { type: 'object', nullable: true, required: ['id', 'title'], properties: { id: gameId, title: { type: 'string' } } },
      },
    },
  },
};
const activityVisibilitySchema = {
  type: 'object', required: ['sharePlayTime', 'shareLauncherActivity'], additionalProperties: false,
  properties: { sharePlayTime: { type: 'boolean' }, shareLauncherActivity: { type: 'boolean' } },
};
const ownProfileSchema = {
  type: 'object', required: ['profileId', 'displayName', 'visibility'], properties: { ...publicProfileFields, visibility },
};
const ownProfileResponse = { security: [{ platformBearer: [] }], response: { 200: ownProfileSchema } };

async function sendProfile(request: FastifyRequest, reply: FastifyReply, lookup: () => Promise<unknown>) {
  try {
    const profile = await lookup();
    return profile ?? reply.code(404).send({ status: 'not_found' });
  } catch (error) {
    request.log.error({ error: error instanceof Error ? error.name : 'Unknown' }, 'Profile operation failed');
    return reply.code(503).send({ status: 'unavailable' });
  }
}

export function registerAccounts(app: FastifyInstance, pool: Pool, authenticate: AccountAuthenticator) {
  async function ownProfile(
    request: FastifyRequest, reply: FastifyReply, operation: (identity: AccountIdentity) => Promise<unknown>,
  ) {
    reply.header('cache-control', 'no-store');
    const identity = await authenticate(request.headers.authorization);
    if (!identity) return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
    if (!identity.scopes.includes('profile')) return reply.code(403).send({ status: 'forbidden' });
    return sendProfile(request, reply, () => operation(identity));
  }

  app.put('/v1/me', { schema: ownProfileResponse }, (request, reply) =>
    ownProfile(request, reply, (identity) => provisionAccount(pool, identity)));

  app.get('/v1/me', { schema: ownProfileResponse }, (request, reply) =>
    ownProfile(request, reply, (identity) => readAccount(pool, identity)));

  app.patch<{ Body: ProfilePatch }>('/v1/me/profile', {
    bodyLimit: 1024,
    schema: {
      ...ownProfileResponse,
      body: {
        type: 'object', minProperties: 1, additionalProperties: false,
        properties: { displayName, visibility },
      },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const patch = request.body;
    if (patch.displayName === undefined && patch.visibility === undefined) {
      return reply.code(400).send({ status: 'invalid_profile' });
    }
    if (typeof patch.displayName === 'string') {
      const name = patch.displayName.normalize('NFC').trim();
      if (!name || [...name].length > 64 || /[\p{Cc}\p{Cs}\u202a-\u202e\u2066-\u2069]/u.test(name)) {
        return reply.code(400).send({ status: 'invalid_display_name' });
      }
      patch.displayName = name;
    }
    return updateOwnProfile(pool, identity, patch);
  }));

  app.get('/v1/me/play-time', {
    schema: { security: ownProfileResponse.security, response: { 200: playTimeSummarySchema } },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const profile = await readAccount(pool, identity);
    return profile && readPlayTime(pool, profile.profileId);
  }));

  app.post<{ Body: { intervals: PlayTimeInterval[] } }>('/v1/me/play-time', {
    bodyLimit: 16_384,
    schema: {
      security: ownProfileResponse.security,
      body: {
        type: 'object', additionalProperties: false, required: ['intervals'],
        properties: { intervals: { type: 'array', minItems: 1, maxItems: 64, items: playTimeIntervalSchema } },
      },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const profile = await readAccount(pool, identity);
    if (!profile) return null;
    const latestEnd = Date.now() + 5 * 60_000;
    const intervals = request.body.intervals;
    if (intervals.some(({ startedAtMs, durationMs }) => startedAtMs + durationMs > latestEnd))
      return reply.code(400).send({ status: 'invalid_play_time' });
    try {
      await recordPlayTime(pool, profile.profileId, intervals);
    } catch (error) {
      if (typeof error === 'object' && error && 'code' in error && error.code === '23503')
        return reply.code(422).send({ status: 'unknown_catalog_game' });
      throw error;
    }
    return reply.code(204).send();
  }));

  const visibilityResponse = { security: ownProfileResponse.security, response: { 200: activityVisibilitySchema } };
  app.get('/v1/me/activity-visibility', { schema: visibilityResponse }, (request, reply) =>
    ownProfile(request, reply, (identity) => readActivityVisibility(pool, identity)));
  app.put<{ Body: ActivityVisibility }>('/v1/me/activity-visibility', {
    bodyLimit: 256,
    schema: { ...visibilityResponse, body: activityVisibilitySchema },
  }, (request, reply) => ownProfile(request, reply, (identity) =>
    updateActivityVisibility(pool, identity, request.body)));

  app.put<{ Body: { gameId: string | null } }>('/v1/me/launcher-presence', {
    bodyLimit: 256,
    schema: {
      security: ownProfileResponse.security,
      body: {
        type: 'object', required: ['gameId'], additionalProperties: false,
        properties: { gameId: { ...gameId, nullable: true } },
      },
    },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    const digest = nativeSessionHash(request.headers.authorization);
    if (!digest)
      return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
    return sendProfile(request, reply, async () => {
      try {
        if (!await refreshLauncherPresence(pool, digest, request.body.gameId))
          return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
      } catch (error) {
        if (typeof error === 'object' && error && 'constraint' in error && error.constraint === 'launcher_presence_game_id_fkey')
          return reply.code(422).send({ status: 'unknown_catalog_game' });
        throw error;
      }
      return reply.code(204).send();
    });
  });

  app.get<{ Params: { profileId: string } }>('/v1/profiles/:profileId', {
    schema: {
      params: { type: 'object', required: ['profileId'], properties: { profileId: { type: 'string', format: 'uuid' } } },
      response: { 200: publicProfileSchema },
    },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    return sendProfile(request, reply, () => readPublicProfile(pool, request.params.profileId));
  });
}
