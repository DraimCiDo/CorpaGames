import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import { readAccount } from './accounts.js';
import type { AccountIdentity } from './oidc.js';
import {
  createLobby, issueLobbyInvite, joinLobby, leaveLobby, listLobbies, listLobbyModes,
  lobbyModes, readLobby, renewLobby, setLobbyReady,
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
const params = { type: 'object', required: ['lobbyId'], properties: { lobbyId: uuid } };
const roomSchema = { security, params };
const gameQuery = {
  type: 'object', required: ['gameId'], additionalProperties: false, properties: { gameId: uuid },
};

export function registerLobbies(app: FastifyInstance, pool: Pool, ownProfile: OwnProfile) {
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
  app.get('/v1/me/lobbies', { schema: { security } },
    (request, reply) => account(request, reply, (owner) => listLobbies(pool, owner)));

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

  app.put<{ Params: LobbyParams; Body: { code?: string } }>(membership, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, properties: { code: { type: 'string', pattern: '^[A-Za-z0-9_-]{32}$' } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const status = await joinLobby(pool, owner, request.params.lobbyId, request.body?.code);
    if (status === 'lobby_full') return reply.code(409).send({ status });
    return status === 'joined' ? reply.code(204).send() : null;
  }));

  app.patch<{ Params: LobbyParams; Body: { ready: boolean } }>(membership, {
    schema: { ...roomSchema, body: {
      type: 'object', additionalProperties: false, required: ['ready'], properties: { ready: { type: 'boolean' } },
    } },
  }, (request, reply) => account(request, reply, async (owner) => {
    const found = await setLobbyReady(pool, owner, request.params.lobbyId, request.body.ready);
    return found ? reply.code(204).send() : null;
  }));

  app.delete<{ Params: LobbyParams }>(membership, { schema: roomSchema },
    (request, reply) => account(request, reply, async (owner) => {
      await leaveLobby(pool, owner, request.params.lobbyId);
      return reply.code(204).send();
    }));

  app.put<{ Params: LobbyParams }>(`${room}/heartbeat`, { schema: roomSchema },
    (request, reply) => account(request, reply, (owner) => renewLobby(pool, owner, request.params.lobbyId)));

  app.post<{ Params: LobbyParams }>(`${room}/invitations`, { schema: roomSchema },
    (request, reply) => account(request, reply, async (owner) => {
      const invite = await issueLobbyInvite(pool, owner, request.params.lobbyId);
      return invite ? reply.code(201).send(invite) : null;
    }));
}
