import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import { profileVisibilities, provisionAccount, readAccount, readPublicProfile, updateOwnProfile } from './accounts.js';
import type { ProfilePatch } from './accounts.js';
import type { AccountAuthenticator, AccountIdentity } from './oidc.js';
import { playTimeIntervalSchema, playTimeSummarySchema, readPlayTime, recordPlayTime } from './play-time.js';
import type { PlayTimeInterval } from './play-time.js';
import { deleteNativeAccount, exportAccountData, listAccountProviders, unlinkNativeProvider } from './account-data.js';
import { nativeSessionHash } from './native-auth.js';
import { readActivityVisibility, refreshLauncherPresence, updateActivityVisibility } from './profile-activity.js';
import type { ActivityVisibility } from './profile-activity.js';
import { changeFriend, findFriendProfile, friendActions, listFriends, searchFriendProfiles } from './friends.js';
import { compareLocalProgress, publishLocalProgress, unpublishLocalProgress } from './local-achievements.js';
import { readAchievementWallet } from './achievement-wallet.js';
import { registerCloudSaves } from './cloud-save-routes.js';
import { registerLobbies } from './lobby-routes.js';
import type { SaveStorage } from './cloud-save-storage.js';
import type { FriendAction } from './friends.js';

import { markDirectMessagesRead, readDirectMessages, sendDirectMessage } from './direct-messages.js';
import type { MessageDraft, MessagePage } from './direct-messages.js';

import { reportChatMessage, reportReasons } from './chat-moderation.js';
import type { ReportReason } from './chat-moderation.js';

import { reportAccountProfile } from './profile-reports.js';
import { issueTransfer, redeemTransfer } from './contact-transfer.js';
import type { LegacyContact } from './contact-transfer.js';

import { customizationSchema, customizationProperties, normalizeProfileImage, readCustomization, saveCustomization } from './profile-customization.js';
import type { CustomizationDraft } from './profile-customization.js';

const displayName = { type: 'string', nullable: true, minLength: 1, maxLength: 64 };
const visibility = { type: 'string', enum: profileVisibilities };
const publicProfileFields = { profileId: { type: 'string', format: 'uuid' }, displayName };
const uuid = { type: 'string', format: 'uuid' };
const profileParams = { type: 'object', required: ['profileId'], properties: { profileId: uuid } };
const messageCursor = { type: 'string', pattern: '^(0|[1-9][0-9]{0,17})$' };
const messageBody = { type: 'string', minLength: 1, maxLength: 2000 };
const messageSchema = {
  type: 'object', required: ['id', 'senderId', 'clientId', 'body', 'sentAt'],
  properties: { id: messageCursor, senderId: uuid, clientId: uuid, body: messageBody, sentAt: { type: 'string', format: 'date-time' } },
};
const activitySchema = {
  type: 'object', nullable: true, required: ['online', 'game'], properties: {
    online: { type: 'boolean' },
    game: { type: 'object', nullable: true, required: ['id', 'title'], properties: { id: uuid, title: { type: 'string' } } },
  },
};
const publicProfileSchema = {
  type: 'object', required: ['profileId', 'displayName'], properties: {
    customization: customizationSchema,
    memberSince: { type: 'string', format: 'date-time' },
    social: { type: 'object', required: ['friendCount', 'friends'], properties: {
      friendCount: { type: 'integer', minimum: 0 }, friends: { type: 'array', maxItems: 12, items: {
        type: 'object', required: ['profileId', 'displayName'], properties: publicProfileFields,
      } },
    } },
    relationship: { type: 'object', required: ['relation', 'relationshipId'], properties: {
      relation: { type: 'string', enum: ['self', 'friend', 'incoming', 'outgoing', 'none'] },
      relationshipId: { ...uuid, nullable: true },
    } },
    ...publicProfileFields, playTimeMilliseconds: { type: 'integer', minimum: 0 }, activity: activitySchema,
    games: { type: 'array', maxItems: 20, items: {
      type: 'object', required: ['gameId', 'title', 'milliseconds', 'lastPlayedAtMs'], properties: {
        gameId: uuid, title: { type: 'string' }, milliseconds: { type: 'integer', minimum: 0 },
        lastPlayedAtMs: { type: 'integer', minimum: 0 },
      },
    } },
  },
};
const friendListSchema = {
  type: 'object', required: ['contacts'],
  properties: { contacts: { type: 'array', items: {
    type: 'object', required: ['profileId', 'displayName', 'relation', 'relationshipId', 'publicProfile', 'canViewProfile', 'activity', 'unreadMessages'],
    properties: {
      ...publicProfileFields, relation: { type: 'string', enum: ['friend', 'incoming', 'outgoing', 'blocked'] },
      unreadMessages: { type: 'integer', minimum: 0 },
      relationshipId: { ...uuid, nullable: true }, publicProfile: { type: 'boolean' },
      canViewProfile: { type: 'boolean' }, activity: activitySchema,
    },
  } } },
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

export function registerAccounts(app: FastifyInstance, pool: Pool, authenticate: AccountAuthenticator,
  notifyChat: (...owners: string[]) => void, notifyLobbies: (...owners: string[]) => void, notifyRooms: (...owners: string[]) => void, saveStorage?: SaveStorage,
) {
  async function ownProfile(
    request: FastifyRequest, reply: FastifyReply, operation: (identity: AccountIdentity) => Promise<unknown>,
  ) {
    reply.header('cache-control', 'no-store');
    const identity = await authenticate(request.headers.authorization);
    if (!identity) return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
    if (!identity.scopes.includes('profile')) return reply.code(403).send({ status: 'forbidden' });
    return sendProfile(request, reply, () => operation(identity));
  }

  if (saveStorage) registerCloudSaves(app, pool, saveStorage, ownProfile);
  registerLobbies(app, pool, ownProfile, notifyLobbies, notifyRooms);

  app.put('/v1/me', { schema: ownProfileResponse }, (request, reply) =>
    ownProfile(request, reply, (identity) => provisionAccount(pool, identity)));

  app.get('/v1/me', { schema: ownProfileResponse }, (request, reply) =>
    ownProfile(request, reply, (identity) => readAccount(pool, identity)));

  const exports = new Set<string>();
  app.get('/v1/me/export', { schema: { security: ownProfileResponse.security } }, (request, reply) =>
    ownProfile(request, reply, async identity => {
      const owner = await readAccount(pool, identity);
      if (!owner) return null;
      if (exports.has(owner.profileId)) return reply.code(409).send({ status: 'export_in_progress' });
      exports.add(owner.profileId);
      const stream = exportAccountData(pool, owner.profileId);
      stream.once('close', () => exports.delete(owner.profileId));
      return reply.type('application/x-ndjson')
        .header('content-disposition', `attachment; filename="corpagames-${owner.profileId}.jsonl"`)
        .header('x-content-type-options', 'nosniff').send(stream);
    }));

  let accountChanges = 0;
  app.delete<{ Body: { profileId: string; password: string } }>('/v1/me', {
    bodyLimit: 3072,
    config: { rateLimit: { max: 6, timeWindow: '1 hour' } },
    schema: { security: ownProfileResponse.security, body: {
      type: 'object', additionalProperties: false, required: ['profileId', 'password'],
      properties: { profileId: uuid, password: { type: 'string', minLength: 12, maxLength: 128 } },
    } },
  }, (request, reply) => ownProfile(request, reply, async () => {
    if (accountChanges >= 2) return reply.header('retry-after', '5').code(429).send({ status: 'retry_later' });
    ++accountChanges;
    try {
      const result = await deleteNativeAccount(pool, request.headers.authorization,
        request.body.profileId.toLowerCase(), request.body.password);
      if (result.status === 'unauthenticated') return reply.code(401).send({ status: result.status });
      if (result.status === 'invalid_password') return reply.code(403).send({ status: result.status });
      if (result.status !== 'deleted') return reply.code(409).send({ status: result.status });
      notifyRooms(...result.affected);
      notifyChat(...result.affected);
      notifyLobbies(...result.affected);
      return reply.code(204).send();
    } finally { --accountChanges; }
  }));

  app.get('/v1/me/providers', { schema: { security: ownProfileResponse.security } }, (request, reply) =>
    ownProfile(request, reply, async identity => {
      const owner = await readAccount(pool, identity);
      return owner ? listAccountProviders(pool, owner.profileId) : null;
    }));
  app.delete<{ Params: { provider: string }; Body: { profileId: string; password: string; subject: string } }>(
    '/v1/me/providers/:provider', {
      bodyLimit: 3072, config: { rateLimit: { max: 6, timeWindow: '1 hour' } },
      schema: { security: ownProfileResponse.security,
        params: { type: 'object', required: ['provider'], properties: {
          provider: { type: 'string', pattern: '^[a-z][a-z0-9_-]{0,31}$' },
        } }, body: { type: 'object', additionalProperties: false, required: ['profileId', 'password', 'subject'],
          properties: { profileId: uuid, password: { type: 'string', minLength: 12, maxLength: 128 },
            subject: { type: 'string', minLength: 1, maxLength: 255 } },
        },
      },
    }, (request, reply) => ownProfile(request, reply, async () => {
      if (accountChanges >= 2) return reply.header('retry-after', '5').code(429).send({ status: 'retry_later' });
      ++accountChanges;
      try {
        const result = await unlinkNativeProvider(pool, request.headers.authorization, request.body.profileId.toLowerCase(),
          request.body.password, request.params.provider, request.body.subject);
        if (result.status === 'unauthenticated') return reply.code(401).send({ status: result.status });
        if (result.status === 'invalid_password') return reply.code(403).send({ status: result.status });
        if (result.status !== 'unlinked') return reply.code(409).send({ status: result.status });
        return reply.code(204).send();
      } finally { --accountChanges; }
    }));

  app.get<{ Querystring: { before?: string } }>('/v1/me/wallet', {
    schema: {
      security: ownProfileResponse.security,
      querystring: { type: 'object', properties: { before: { type: 'string', pattern: '^[1-9][0-9]{0,18}$' } } },
      response: { 200: {
        type: 'object',
        required: ['balance', 'entries', 'nextBefore'],
        properties: {
          balance: { type: 'string' },
          nextBefore: { type: ['string', 'null'] },
          entries: { type: 'array', items: {
            type: 'object',
            required: ['id', 'delta', 'recordedAt', 'achievement', 'game', 'reversesId', 'policyVersion'],
            properties: {
              id: { type: 'string' }, delta: { type: 'integer' }, recordedAt: { type: 'string', format: 'date-time' },
              achievement: { type: 'string' }, game: { type: 'string' }, reversesId: { type: ['string', 'null'] },
              policyVersion: { type: 'integer' },
            },
          } },
        },
      } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const { before } = request.query;
    if (before && BigInt(before) > 9223372036854775807n)
      return reply.code(400).send({ status: 'invalid_cursor' });
    const owner = await readAccount(pool, identity);
    return owner ? readAchievementWallet(pool, owner.profileId, before) : null;
  }));

  const progressPath = '/v1/me/achievement-progress/steam/:appId';
  const progressSchema = {
    security: ownProfileResponse.security,
    params: { type: 'object', required: ['appId'], properties: {
      appId: { type: 'integer', minimum: 1, maximum: 4294967295 },
    } },
  };
  app.get<{ Params: { appId: number } }>(progressPath, { schema: progressSchema }, (request, reply) =>
    ownProfile(request, reply, async (identity) => {
      const owner = await readAccount(pool, identity);
      return owner ? compareLocalProgress(pool, owner.profileId, request.params.appId) : null;
    }));
  app.put<{ Params: { appId: number }; Body: { unlockedIds: string[] } }>(progressPath, {
    bodyLimit: 1024 * 1024,
    schema: { ...progressSchema, body: {
      type: 'object', required: ['unlockedIds'], additionalProperties: false,
      properties: { unlockedIds: { type: 'array', uniqueItems: true, maxItems: 10_000,
        items: { type: 'string', minLength: 1, maxLength: 250, pattern: '^[^\\x00-\\x1f\\x7f]+$' },
      } },
    } },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    return owner ? publishLocalProgress(pool, owner.profileId, request.params.appId, request.body.unlockedIds) : null;
  }));
  app.delete<{ Params: { appId: number } }>(progressPath, { schema: progressSchema }, (request, reply) =>
    ownProfile(request, reply, async (identity) => {
      const owner = await readAccount(pool, identity);
      return owner ? unpublishLocalProgress(pool, owner.profileId, request.params.appId) : null;
    }));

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
        properties: { gameId: { ...uuid, nullable: true } },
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

  app.get('/v1/me/profile-customization', {
    schema: { security: ownProfileResponse.security, response: { 200: customizationSchema } },
  }, (request, reply) => ownProfile(request, reply, async identity => {
    const owner = await readAccount(pool, identity);
    return owner && readCustomization(pool, owner.profileId);
  }));

  let imageOperations = 0;
  app.put<{ Body: CustomizationDraft }>('/v1/me/profile-customization', {
    bodyLimit: 6 * 1024 * 1024,
    config: { rateLimit: { max: 20, timeWindow: '1 minute' } },
    schema: {
      security: ownProfileResponse.security,
      body: { type: 'object', additionalProperties: false,
        required: ['summary', 'theme', 'favoriteGenres', 'showFriends'], properties: {
          ...customizationProperties,
          avatarUpload: { type: 'string', nullable: true, maxLength: 2796204 },
          coverUpload: { type: 'string', nullable: true, maxLength: 2796204 },
        },
      }, response: { 200: customizationSchema },
    },
  }, (request, reply) => ownProfile(request, reply, async identity => {
    const owner = await readAccount(pool, identity);
    if (!owner) return null;
    if (imageOperations >= 2) return reply.header('retry-after', '1').code(429).send({ status: 'retry_later' });
    const draft = request.body;
    draft.summary = draft.summary.normalize('NFC').trim();
    if (/[\p{Cs}\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f\u202a-\u202e\u2066-\u2069]/u.test(draft.summary))
      return reply.code(400).send({ status: 'invalid_summary' });
    ++imageOperations;
    let avatar, cover;
    try {
      avatar = await normalizeProfileImage(draft.avatarUpload, false);
      cover = await normalizeProfileImage(draft.coverUpload, true);
    } catch {
      return reply.code(400).send({ status: 'invalid_image' });
    } finally { --imageOperations; }
    return saveCustomization(pool, identity, draft, avatar, cover);
  }));

  app.get('/v1/me/friends', {
    schema: { security: ownProfileResponse.security, response: { 200: friendListSchema } },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    return owner && listFriends(pool, owner.profileId);
  }));

  app.get<{ Querystring: { q: string } }>('/v1/me/friends/search', {
    config: { rateLimit: { max: 30, timeWindow: '1 minute' } },
    schema: {
      security: ownProfileResponse.security,
      querystring: {
        type: 'object', required: ['q'], additionalProperties: false,
        properties: { q: { type: 'string', minLength: 2, maxLength: 64 } },
      },
      response: { 200: {
        type: 'object', required: ['profiles', 'truncated'], properties: {
          profiles: { type: 'array', maxItems: 20, items: {
            type: 'object', required: ['profileId', 'displayName'], properties: publicProfileFields,
          } },
          truncated: { type: 'boolean' },
        },
      } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const name = request.query.q.normalize('NFC').trim();
    if ([...name].length < 2 || [...name].length > 64 || /[\p{Cc}\p{Cs}\u202a-\u202e\u2066-\u2069]/u.test(name))
      return reply.code(400).send({ status: 'invalid_search' });
    const owner = await readAccount(pool, identity);
    return owner && searchFriendProfiles(pool, owner.profileId, name);
  }));

  app.get<{ Params: { profileId: string } }>('/v1/me/friends/:profileId', {
    schema: {
      security: ownProfileResponse.security, params: profileParams,
      response: { 200: { type: 'object', required: ['profileId', 'displayName'], properties: publicProfileFields } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    return owner && findFriendProfile(pool, owner.profileId, request.params.profileId.toLowerCase());
  }));

  app.post<{ Params: { profileId: string }; Body: { action: FriendAction; relationshipId?: string } }>(
    '/v1/me/friends/:profileId', {
      bodyLimit: 256,
      schema: {
        security: ownProfileResponse.security, params: profileParams,
        body: {
          type: 'object', required: ['action'], additionalProperties: false,
          properties: { action: { type: 'string', enum: friendActions }, relationshipId: uuid },
        },
      },
    }, (request, reply) => ownProfile(request, reply, async (identity) => {
      const owner = await readAccount(pool, identity);
      if (!owner) return null;
      const { action, relationshipId } = request.body;
      if ((action === 'accept' || action === 'remove') && !relationshipId)
        return reply.code(400).send({ status: 'relationship_id_required' });
      const result = await changeFriend(pool, owner.profileId, request.params.profileId.toLowerCase(), action,
        relationshipId?.toLowerCase());
      if (result === 'changed') {
        notifyChat(owner.profileId, request.params.profileId.toLowerCase());
        notifyLobbies(owner.profileId, request.params.profileId.toLowerCase());
      }
      if (result === 'ok' || result === 'changed') return reply.code(204).send();
      if (result === 'unavailable') return null;
      return reply.code(result === 'self' ? 400 : 409).send({ status: result });
    }),
  );

  app.post<{ Params: { profileId: string }; Body: { reason: ReportReason; clientId: string } }>(
    '/v1/me/profile-reports/:profileId', {
      bodyLimit: 256,
      schema: {
        security: ownProfileResponse.security, params: profileParams,
        body: {
          type: 'object', additionalProperties: false, required: ['reason', 'clientId'],
          properties: { reason: { type: 'string', enum: reportReasons }, clientId: uuid },
        },
      },
    }, (request, reply) => ownProfile(request, reply, async (identity) => {
      const owner = await readAccount(pool, identity);
      if (!owner) return null;
      const result = await reportAccountProfile(pool, owner.profileId, request.params.profileId.toLowerCase(),
        request.body.clientId.toLowerCase(), request.body.reason);
      if (result === 'not_found') return null;
      if (result === 'rate_limited')
        return reply.header('retry-after', '86400').code(429).send({ status: result });
      if (result === 'conflict') return reply.code(409).send({ status: result });
      return reply.code(204).send();
    }),
  );

  const fingerprint = { type: 'string', pattern: '^[0-9a-f]{64}$' };
  const transferCode = { type: 'string', pattern: '^[A-Za-z0-9_-]{24}$' };
  const transferProperties = { ownKey: fingerprint, peerKey: fingerprint };
  app.post<{ Body: LegacyContact }>('/v1/me/contact-transfers', {
    bodyLimit: 512,
    schema: {
      security: ownProfileResponse.security,
      body: { type: 'object', additionalProperties: false, required: ['ownKey', 'peerKey'], properties: transferProperties },
      response: { 200: {
        type: 'object', required: ['code', 'expiresIn'], properties: { code: transferCode, expiresIn: { type: 'integer' } },
      } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    if (!owner) return null;
    if (request.body.ownKey === request.body.peerKey) return reply.code(400).send({ status: 'invalid_contact' });
    return issueTransfer(pool, owner.profileId, request.body);
  }));

  app.post<{ Body: LegacyContact & { code: string } }>('/v1/me/contact-transfers/redeem', {
    bodyLimit: 512,
    schema: {
      security: ownProfileResponse.security,
      body: { type: 'object', additionalProperties: false, required: ['ownKey', 'peerKey', 'code'],
        properties: { ...transferProperties, code: transferCode } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    if (!owner) return null;
    const result = await redeemTransfer(pool, owner.profileId, request.body, request.body.code);
    if (!result) return null;
    if (result.changed) notifyChat(owner.profileId, result.issuer);
    return reply.code(204).send();
  }));

  const chatPath = '/v1/me/friends/:profileId/messages';
  const chatSchema = { security: ownProfileResponse.security, params: profileParams };

  app.get<{ Params: { profileId: string }; Querystring: MessagePage }>(chatPath, {
    schema: {
      ...chatSchema,
      querystring: {
        type: 'object', not: { required: ['before', 'after'] },
        properties: { before: messageCursor, after: messageCursor, limit: { type: 'integer', minimum: 1, maximum: 100 } },
      },
      response: { 200: {
        type: 'object', required: ['messages', 'hasMore', 'lastReadId', 'unread'],
        properties: {
          messages: { type: 'array', items: messageSchema }, hasMore: { type: 'boolean' },
          lastReadId: messageCursor, unread: { type: 'integer', minimum: 0 },
        },
      } },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    return owner && readDirectMessages(pool, owner.profileId, request.params.profileId.toLowerCase(), request.query);
  }));

  app.post<{ Params: { profileId: string }; Body: MessageDraft }>(chatPath, {
    bodyLimit: 16_384,
    schema: {
      ...chatSchema,
      body: {
        type: 'object', required: ['clientId', 'body'], additionalProperties: false,
        properties: { clientId: uuid, body: messageBody },
      },
      response: { 200: messageSchema, 201: messageSchema },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    if (!owner) return null;
    const body = request.body.body.trim();
    if (!body || /[\u0000\p{Cs}]/u.test(body)) return reply.code(400).send({ status: 'invalid_message' });
    const result = await sendDirectMessage(pool, owner.profileId, request.params.profileId.toLowerCase(), {
      body, clientId: request.body.clientId.toLowerCase(),
    });
    if (!result) return null;
    if (result.status === 'client_id_conflict') return reply.code(409).send({ status: result.status });
    if (result.status === 'chat_suspended') return reply.code(403).send({ status: result.status });
    if (result.status === 'rate_limited') return reply.header('retry-after', '60').code(429).send({ status: result.status });
    if (result.status === 'created') notifyChat(owner.profileId, request.params.profileId.toLowerCase());
    return reply.code(result.status === 'created' ? 201 : 200).send(result.message);
  }));

  app.put<{ Params: { profileId: string }; Body: { through: string } }>(chatPath + '/read', {
    bodyLimit: 256,
    schema: {
      ...chatSchema,
      body: {
        type: 'object', required: ['through'], additionalProperties: false,
        properties: { through: messageCursor },
      },
    },
  }, (request, reply) => ownProfile(request, reply, async (identity) => {
    const owner = await readAccount(pool, identity);
    if (!owner) return null;
    const result = await markDirectMessagesRead(pool, owner.profileId, request.params.profileId.toLowerCase(), request.body.through);
    if (result === 'unknown_message') return reply.code(422).send({ status: result });
    if (!result) return null;
    notifyChat(owner.profileId);
    return reply.code(204).send();
  }));

  app.post<{ Params: { messageId: string }; Body: { reason: ReportReason } }>(
    '/v1/me/chat-reports/:messageId', {
      bodyLimit: 256,
      schema: {
        security: ownProfileResponse.security,
        params: { type: 'object', required: ['messageId'], properties: { messageId: messageCursor } },
        body: {
          type: 'object', required: ['reason'], additionalProperties: false,
          properties: { reason: { type: 'string', enum: reportReasons } },
        },
      },
    }, (request, reply) => ownProfile(request, reply, async (identity) => {
      const owner = await readAccount(pool, identity);
      if (!owner) return null;
      const result = await reportChatMessage(pool, owner.profileId, request.params.messageId, request.body.reason);
      if (result === 'not_found') return null;
      if (result === 'rate_limited')
        return reply.header('retry-after', '86400').code(429).send({ status: result });
      return reply.code(204).send();
    }),
  );

  app.get<{ Params: { profileId: string } }>('/v1/profiles/:profileId', {
    schema: {
      params: profileParams,
      security: [{}, { platformBearer: [] }],
      response: { 200: publicProfileSchema },
    },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store').header('vary', 'Authorization');
    return sendProfile(request, reply, async () => {
      const header = request.headers.authorization;
      const identity = header ? await authenticate(header) : null;
      return readPublicProfile(pool, request.params.profileId, identity?.scopes.includes('profile') ? identity : undefined);
    });
  });
}
