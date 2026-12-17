import { readLobbyCompatibility } from './lobby-compatibility.js';
import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import { readAccount } from './accounts.js';
import type { AccountIdentity } from './oidc.js';
import {
  acceptLobbyInvitation, createLobby, declineLobbyInvitation, inviteLobbyFriend, issueLobbyInvite,
  joinLobby, leaveLobby, listLobbies, listLobbyInvitations, listLobbyModes,
  lobbyMembers, lobbyModes, readLobby, renewLobby, sendLobbyMessage, setLobbyReady, setSteamLobbyInvitation, setLobbySetup,
} from './lobbies.js';
import type { LobbyDraft } from './lobbies.js';

type OwnProfile = (request: FastifyRequest, reply: FastifyReply,
  operation: (identity: AccountIdentity) => Promise<unknown>) => Promise<unknown>;
type LobbyParams = { lobbyId: string };
const uuid = { type: 'string', format: 'uuid' };
const mode = { type: 'string', enum: lobbyModes };
const security = [{ platformBearer: [] }];
const path = '/v1/lobbies';
const room = `${path}/:lobbyId`;
const membership = `${room}/members/me`;
const inbox = '/v1/me/lobby-invitations';
const itemSchema = { security, params: {
  type: 'object', required: ['invitationId'], properties: { invitationId: uuid },
} };
const params = { type: 'object', required: ['lobbyId'], properties: { lobbyId: uuid } };
const roomSchema = { security, params };
const gameQuery = {
  type: 'object', required: ['gameId'], additionalProperties: false, properties: { gameId: uuid },
};

export function registerLobbies(app: FastifyInstance, pool: Pool, ownProfile: OwnProfile,
  notifyLobbies: (...profiles: string[]) => void, notifyRooms: (...profiles: string[]) => void,
) {
  const account = (request: FastifyRequest, reply: FastifyReply, operation: (profileId: string) => Promise<unknown>) =>
    ownProfile(request, reply, async (identity) => {
      const profile = await readAccount(pool, identity);
      return profile ? operation(profile.profileId) : null;
    });

  app.get<{ Querystring: { gameId: string } }>(`${path}/modes`, {
    schema: { security, querystring: gameQuery },
  }, (request, reply) => account(request, reply, () => listLobbyModes(pool, request.query.gameId)));

  app.get<{ Querystring: { gameId: string } }>(path, { schema: { security, querystring: gameQuery } },
    (request, reply) => account(request, reply, (owner) => listLobbies(pool, owner, request.query.gameId)));
  app.get<{ Querystring: { gameId: string } }>(`${path}/compatibility`, { schema: { security, querystring: gameQuery } },
    (request, reply) => account(request, reply, () => readLobbyCompatibility(pool, request.query.gameId)));

  app.get('/v1/me/lobbies', { schema: { security } },
    (request, reply) => account(request, reply, (owner) => listLobbies(pool, owner)));

  app.get(inbox, { schema: { security } },
    (request, reply) => account(request, reply, (owner) => listLobbyInvitations(pool, owner)));
  app.post<{ Params: LobbyParams; Body: { recipientId: string } }>(`${room}/friend-invitations`, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['recipientId'], properties: { recipientId: uuid },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const recipient = request.body.recipientId.toLowerCase();
    if (!await inviteLobbyFriend(pool, owner, request.params.lobbyId, recipient)) return null;
    notifyLobbies(recipient);
    return reply.code(204).send();
  }));
  app.put<{ Params: { invitationId: string } }>(`${inbox}/:invitationId`, { schema: itemSchema },
    (request, reply) => account(request, reply, async (owner) => {
      const result = await acceptLobbyInvitation(pool, owner, request.params.invitationId);
      if (result.status === 'lobby_full') return reply.code(409).send({ status: result.status });
      if (result.status !== 'joined') return null;
      notifyLobbies(owner);
      notifyRooms(...await lobbyMembers(pool, result.lobbyId!));
      return { lobbyId: result.lobbyId };
    }));
  app.delete<{ Params: { invitationId: string } }>(`${inbox}/:invitationId`, { schema: itemSchema },
    (request, reply) => account(request, reply, async (owner) => {
      if (await declineLobbyInvitation(pool, owner, request.params.invitationId)) notifyLobbies(owner);
      return reply.code(204).send();
    }));

  app.post<{ Body: LobbyDraft }>(path, {
    schema: { security, body: {
      type: 'object', additionalProperties: false, required: ['gameId', 'mode', 'visibility', 'capacity'],
      properties: {
        gameId: uuid, mode, visibility: { type: 'string', enum: ['public', 'private'] },
        capacity: { type: 'integer', minimum: 2, maximum: 16 },
      },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const result = await createLobby(pool, owner, request.body);
    if ('id' in result) return reply.code(result.status === 'created' ? 201 : 200).send({ id: result.id });
    return reply.code(result.status === 'unsupported_mode' ? 422 : 409).send(result);
  }));

  app.get<{ Params: LobbyParams }>(room, { schema: roomSchema },
    (request, reply) => account(request, reply, (owner) => readLobby(pool, owner, request.params.lobbyId)));

  app.put<{ Params: LobbyParams; Body: Record<string, string> }>(`${room}/setup`, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['edition', 'store', 'platform', 'build', 'runtime'],
      properties: Object.fromEntries(['edition', 'store', 'platform', 'build', 'runtime']
        .map(key => [key, { type: 'string', minLength: 1, maxLength: 100 }])),
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    if (!await setLobbySetup(pool, owner, request.params.lobbyId, request.body)) return null;
    notifyRooms(...await lobbyMembers(pool, request.params.lobbyId));
    return reply.code(204).send();
  }));

  app.put<{ Params: LobbyParams; Body: { invitation: string } }>(`${room}/connection`, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['invitation'],
      properties: { invitation: { type: 'string', maxLength: 120 } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const result = await setSteamLobbyInvitation(pool, owner, request.params.lobbyId, request.body.invitation);
    if (result === 'invalid') return reply.code(400).send({ status: 'invalid_steam_invitation' });
    if (result !== 'saved') return null;
    notifyRooms(...await lobbyMembers(pool, request.params.lobbyId));
    return reply.code(204).send();
  }));

  app.put<{ Params: LobbyParams; Body: { code?: string } }>(membership, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, properties: { code: { type: 'string', pattern: '^[A-Za-z0-9_-]{32}$' } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const status = await joinLobby(pool, owner, request.params.lobbyId, request.body?.code);
    if (status === 'lobby_full') return reply.code(409).send({ status });
    if (status !== 'joined') return null;
    notifyRooms(...await lobbyMembers(pool, request.params.lobbyId));
    return reply.code(204).send();
  }));

  app.patch<{ Params: LobbyParams; Body: { ready: boolean } }>(membership, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['ready'], properties: { ready: { type: 'boolean' } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const found = await setLobbyReady(pool, owner, request.params.lobbyId, request.body.ready);
    if (!found) return null;
    notifyRooms(...await lobbyMembers(pool, request.params.lobbyId));
    return reply.code(204).send();
  }));

  app.delete<{ Params: LobbyParams }>(membership, { schema: roomSchema },
    (request, reply) => account(request, reply, async (owner) => {
      notifyRooms(...await leaveLobby(pool, owner, request.params.lobbyId));
      return reply.code(204).send();
    }));

  app.post<{ Params: LobbyParams; Body: { clientId: string; body: string } }>(`${room}/messages`, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['clientId', 'body'],
      properties: { clientId: uuid, body: { type: 'string', minLength: 1, maxLength: 2000 } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const body = request.body.body.trim();
    if (!body) return reply.code(400).send({ status: 'invalid_message' });
    const result = await sendLobbyMessage(pool, owner, request.params.lobbyId, { ...request.body, body });
    if (!result) return null;
    if (result.status === 'client_id_conflict') return reply.code(409).send(result);
    if (result.status === 'chat_suspended') return reply.code(403).send(result);
    if (result.status === 'rate_limited') return reply.header('retry-after', '60').code(429).send(result);
    notifyRooms(...await lobbyMembers(pool, request.params.lobbyId));
    return reply.code(result.status === 'created' ? 201 : 200).send(result);
  }));

  app.put<{ Params: LobbyParams }>(`${room}/heartbeat`, { schema: roomSchema },
    (request, reply) => account(request, reply, (owner) => renewLobby(pool, owner, request.params.lobbyId)));

  app.post<{ Params: LobbyParams }>(`${room}/invitations`, { schema: roomSchema },
    (request, reply) => account(request, reply, async (owner) => {
      const invite = await issueLobbyInvite(pool, owner, request.params.lobbyId);
      return invite ? reply.code(201).send(invite) : null;
    }));
}
