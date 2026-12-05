import type { FastifyInstance, FastifyReply, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import { readAccount } from './accounts.js';
import { maxSaveBytes, maxSaveFiles, maxSaveRequestBytes, prepareSave, validateSaveManifest } from './cloud-save-manifest.js';
import type { SaveUploadFile } from './cloud-save-manifest.js';
import { expandSaveDelta } from './cloud-save-delta.js';
import type { SaveDeltaFile } from './cloud-save-delta.js';
import { saveDownloadSeconds } from './cloud-save-storage.js';
import type { SaveStorage } from './cloud-save-storage.js';
import {
  clearCloudSaves, readCloudSaveHistory, readCloudSaveReplay, readCloudSaveVersion, removeCloudSaveVersion, restoreCloudSave, uploadCloudSave,
} from './cloud-saves.js';
import type { SaveBase, SaveScope } from './cloud-saves.js';
import type { AccountIdentity } from './oidc.js';

type OwnProfile = (request: FastifyRequest, reply: FastifyReply,
  operation: (identity: AccountIdentity) => Promise<unknown>) => Promise<unknown>;
type Slot = Pick<SaveScope, 'gameId' | 'slot'>;
type Version = Slot & { revisionId: string };
type Upload = SaveBase & { device: string; files: SaveDeltaFile[] };
type Restore = SaveBase & { device: string; sourceRevision: string };
type Clear = SaveBase & { requestId: string };

const uuid = { type: 'string', format: 'uuid' };
const nullableUuid = { ...uuid, nullable: true };
const generation = { generation: nullableUuid };
const base = { ...generation, baseRevision: nullableUuid };
const device = { type: 'string', minLength: 1, maxLength: 64 };
const slotParams = { gameId: uuid, slot: { type: 'string', pattern: '^[a-z0-9][a-z0-9_-]{0,63}$' } };
const versionParams = { ...slotParams, revisionId: uuid };
const security = [{ platformBearer: [] }];
const path = '/v1/me/saves/:gameId/:slot';

function schema(properties: object) {
  return { type: 'object', additionalProperties: false, required: Object.keys(properties), properties };
}

function normalizedBase({ generation, baseRevision }: SaveBase): SaveBase {
  return { generation: generation?.toLowerCase() ?? null, baseRevision: baseRevision?.toLowerCase() ?? null };
}

function deviceName(value: string) {
  return /[\p{Cc}\p{Cf}\p{Cs}]/u.test(value) ? '' : value.trim();
}

function sendMutation(reply: FastifyReply, result: { status: string }) {
  const { status } = result;
  const code = status === 'not_found' ? 404 : status === 'quota_exceeded' ? 413
    : status === 'published' || status === 'cleared' || status === 'deleted' ? 200 : 409;
  return reply.code(code).send(result);
}

export function registerCloudSaves(app: FastifyInstance, pool: Pool, store: SaveStorage, ownProfile: OwnProfile) {
  function withScope(request: FastifyRequest<{ Params: Slot }>, reply: FastifyReply,
    operation: (scope: SaveScope) => Promise<unknown>,
  ) {
    return ownProfile(request, reply, async (identity) => {
      const account = await readAccount(pool, identity);
      if (!account) return null;
      const { gameId, slot } = request.params;
      return operation({ profileId: account.profileId, gameId: gameId.toLowerCase(), slot });
    });
  }

  app.get<{ Params: Slot }>(path, { schema: { security, params: schema(slotParams) } }, (request, reply) =>
    withScope(request, reply, (scope) => readCloudSaveHistory(pool, scope)));

  app.get<{ Params: Version }>(`${path}/versions/:revisionId`, {
    schema: { security, params: schema(versionParams) },
  }, (request, reply) => withScope(request, reply, async (scope) => {
    const version = await readCloudSaveVersion(pool, scope, request.params.revisionId);
    if (!version) return null;
    const { objectId, ...metadata } = version;
    const downloadUrl = await store.download(objectId);
    return { ...metadata, downloadUrl, expiresInSeconds: saveDownloadSeconds };
  }));

  app.put<{ Params: Version; Body: Upload }>(`${path}/versions/:revisionId`, {
    bodyLimit: maxSaveRequestBytes,
    schema: { security, params: schema(versionParams), body: schema({
      ...base, device, files: {
        type: 'array', minItems: 1, maxItems: maxSaveFiles,
        items: { ...schema({
          path: { type: 'string', minLength: 1, maxLength: 240 },
          size: { type: 'integer', minimum: 0, maximum: maxSaveBytes },
          sha256: { type: 'string', pattern: '^[a-f0-9]{64}$' },
          data: { type: 'string' },
        }), required: ['path', 'size', 'sha256'] },
      },
    }) },
  }, (request, reply) => withScope(request, reply, async (scope) => {
    const label = deviceName(request.body.device);
    const manifest = validateSaveManifest(request.body.files);
    if (!label || !manifest) return reply.code(400).send({ status: 'invalid_snapshot' });
    const input = { ...normalizedBase(request.body), id: request.params.revisionId.toLowerCase(), device: label };
    let save;
    if (request.body.files.some(file => file.data === undefined)) {
      const supplied = request.body.files.filter(file => file.data !== undefined) as SaveUploadFile[];
      if (!prepareSave(supplied)) return reply.code(400).send({ status: 'invalid_snapshot' });
      const replay = await readCloudSaveReplay(pool, scope, input, manifest);
      if (replay) return sendMutation(reply, replay);
      const previous = input.baseRevision ? await readCloudSaveVersion(pool, scope, input.baseRevision) : null;
      if (!previous) return reply.code(409).send({ status: 'base_not_found' });
      if (previous.generation !== input.generation)
        return reply.code(409).send({ status: 'generation_changed', generation: previous.generation });
      save = expandSaveDelta(request.body.files, previous.manifest, await store.read(previous.objectId));
    } else {
      save = prepareSave(request.body.files as SaveUploadFile[]);
    }
    if (!label || !save) return reply.code(400).send({ status: 'invalid_snapshot' });
    return sendMutation(reply, await uploadCloudSave(pool, store, scope, input, save));
  }));

  app.put<{ Params: Version; Body: Restore }>(`${path}/restores/:revisionId`, {
    schema: { security, params: schema(versionParams), body: schema({ ...base, device, sourceRevision: uuid }) },
  }, (request, reply) => withScope(request, reply, async (scope) => {
    const label = deviceName(request.body.device);
    if (!label) return reply.code(400).send({ status: 'invalid_device' });
    return sendMutation(reply, await restoreCloudSave(pool, scope, {
      ...normalizedBase(request.body), id: request.params.revisionId.toLowerCase(), device: label,
      sourceRevision: request.body.sourceRevision.toLowerCase(),
    }));
  }));

  app.delete<{ Params: Version; Querystring: { generation?: string } }>(`${path}/versions/:revisionId`, {
    schema: { security, params: schema(versionParams), querystring: { type: 'object', properties: { generation: uuid } } },
  }, (request, reply) => withScope(request, reply, async (scope) =>
    sendMutation(reply, await removeCloudSaveVersion(pool, scope, request.params.revisionId.toLowerCase(),
      request.query.generation?.toLowerCase() ?? null))));

  app.post<{ Params: Slot; Body: Clear }>(`${path}/clear`, {
    schema: { security, params: schema(slotParams), body: schema({ ...base, requestId: uuid }) },
  }, (request, reply) => withScope(request, reply, async (scope) =>
    sendMutation(reply, await clearCloudSaves(pool, scope, {
      ...normalizedBase(request.body), requestId: request.body.requestId.toLowerCase(),
    }))));
}
