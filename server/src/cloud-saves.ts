import { randomUUID } from 'node:crypto';
import type { Pool, PoolClient } from 'pg';
import { sha256 } from './cloud-save-manifest.js';
import type { SaveFile, prepareSave } from './cloud-save-manifest.js';
import type { SaveStorage } from './cloud-save-storage.js';

export const saveQuota = { accountBytes: 128 * 1024 * 1024, accountVersions: 128, slotVersions: 20 };

export type SaveScope = { profileId: string; gameId: string; slot: string };
export type SaveBase = { generation: string | null; baseRevision: string | null };
type VersionInput = SaveBase & { id: string; device: string };
type Owner = [accountId: string, gameId: string, slot: string];
type Stream = { generation: string | null; head: string | null };
type Version = { id: string; device: string; parent: string | null; createdAt: Date; published: boolean };
type StoredVersion = Version & { objectId: string | null; fingerprint: string };
type Mutation = { status: string; generation?: string | null; head?: string | null; revision?: Version };

const versionColumns = 'id, device, parent_id AS parent, created_at AS "createdAt", published';
const emptyStream: Stream = { generation: null, head: null };

export async function readCloudSaveHistory(pool: Pool, { profileId, gameId, slot }: SaveScope) {
  const { rows: [result] } = await pool.query(`
    SELECT stream.generation, stream.head_id AS head, COALESCE((
      SELECT json_agg(json_build_object(
        'id', v.id, 'device', v.device, 'parent', v.parent_id, 'createdAt', v.created_at,
        'published', v.published, 'size', o.size_bytes
      ) ORDER BY v.created_at DESC, v.id DESC)
      FROM cloud_save_versions AS v JOIN cloud_save_objects AS o ON o.id = v.object_id
      WHERE (v.account_id, v.game_id, v.slot) = (account.id, game.id, $3)
    ), '[]'::json) AS versions
    FROM accounts AS account JOIN catalog_games AS game ON game.id = $2
    LEFT JOIN cloud_save_streams AS stream ON (stream.account_id, stream.game_id, stream.slot) = (account.id, game.id, $3)
    WHERE account.profile_id = $1
  `, [profileId, gameId, slot]);
  return result ? { ...result, quota: saveQuota } : null;
}

export async function readCloudSaveVersion(pool: Pool, { profileId, gameId, slot }: SaveScope, id: string) {
  const { rows: [result] } = await pool.query<Version & { objectId: string; manifest: SaveFile[]; size: number; generation: string | null }>(`
    SELECT v.id, v.device, v.parent_id AS parent, v.created_at AS "createdAt", v.published,
      o.id AS "objectId", o.manifest, o.size_bytes AS size, stream.generation
    FROM cloud_save_versions AS v JOIN cloud_save_objects AS o ON o.id = v.object_id
    JOIN accounts AS account ON account.id = v.account_id
    JOIN cloud_save_streams AS stream USING (account_id, game_id, slot)
    WHERE account.profile_id = $1 AND (v.game_id, v.slot, v.id) = ($2, $3, $4)
  `, [profileId, gameId, slot, id]);
  return result ?? null;
}

async function changeStream(pool: Pool, { profileId, gameId, slot }: SaveScope,
  change: (client: PoolClient, owner: Owner, stream: Stream) => Promise<Mutation>,
) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    // Account-wide lock serializes the quota and all head changes for the owner.
    const { rows: [account] } = await client.query<{ id: string }>(`
      SELECT id FROM accounts WHERE profile_id = $1 AND EXISTS (SELECT FROM catalog_games WHERE id = $2) FOR UPDATE
    `, [profileId, gameId]);
    if (!account) {
      await client.query('ROLLBACK');
      return { status: 'not_found' };
    }
    const owner: Owner = [account.id, gameId, slot];
    const { rows: [stream] } = await client.query<Stream>(`
      SELECT generation, head_id AS head FROM cloud_save_streams WHERE (account_id, game_id, slot) = ($1, $2, $3)
    `, owner);
    const result = await change(client, owner, stream ?? emptyStream);
    await client.query('COMMIT');
    return result;
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

async function lookupVersion(client: PoolClient, owner: Owner, id: string) {
  const { rows: [version] } = await client.query<StoredVersion>(`
    SELECT ${versionColumns}, object_id AS "objectId", fingerprint
    FROM cloud_save_versions WHERE (account_id, game_id, slot, id) = ($1, $2, $3, $4)
  `, [...owner, id]);
  return version;
}

function previousResult(previous: StoredVersion, fingerprint: string, stream: Stream): Mutation {
  const { objectId, fingerprint: recorded, ...revision } = previous;
  if (recorded !== fingerprint) return { status: 'revision_id_in_use', ...stream };
  if (!objectId) return { status: 'version_deleted', ...stream };
  return { status: revision.published ? 'published' : 'conflict_saved', ...stream, revision };
}

async function hasSaveQuota(client: PoolClient, owner: Owner, addBytes: number) {
  const { rows: [usage] } = await client.query<{ slotCount: number; accountCount: number; bytes: string }>(`
    WITH active AS (
      SELECT game_id, slot, object_id FROM cloud_save_versions WHERE account_id = $1 AND object_id IS NOT NULL
    )
    SELECT count(*)::int AS "accountCount",
      count(*) FILTER (WHERE (game_id, slot) = ($2, $3))::int AS "slotCount",
      (SELECT COALESCE(sum(size_bytes), 0)::text FROM cloud_save_objects WHERE id IN (SELECT object_id FROM active)) AS bytes
    FROM active
  `, owner);
  return usage.slotCount < saveQuota.slotVersions && usage.accountCount < saveQuota.accountVersions
    && Number(usage.bytes) + addBytes <= saveQuota.accountBytes;
}

async function writeVersion(client: PoolClient, owner: Owner, stream: Stream, input: VersionInput,
  objectId: string, fingerprint: string, published: boolean,
): Promise<Mutation> {
  await client.query(`
    INSERT INTO cloud_save_streams (account_id, game_id, slot) VALUES ($1, $2, $3) ON CONFLICT DO NOTHING
  `, owner);
  const { rows: [revision] } = await client.query<Version>(`
    INSERT INTO cloud_save_versions (account_id, game_id, slot, id, object_id, fingerprint, parent_id, device, published)
    VALUES ($1, $2, $3, $4, $5, $6, $7, $8, $9) RETURNING ${versionColumns}
  `, [...owner, input.id, objectId, fingerprint, input.baseRevision, input.device, published]);
  if (published) {
    await client.query(`
      UPDATE cloud_save_streams SET head_id = $4 WHERE (account_id, game_id, slot) = ($1, $2, $3)
    `, [...owner, revision.id]);
  }
  return { status: published ? 'published' : 'conflict_saved', generation: stream.generation,
    head: published ? revision.id : stream.head, revision };
}

function uploadFingerprint(input: VersionInput, manifest: SaveFile[]) {
  return sha256(JSON.stringify(['upload', input.generation, input.baseRevision, input.device, manifest]));
}

export async function readCloudSaveReplay(pool: Pool, scope: SaveScope, input: VersionInput, manifest: SaveFile[]) {
  const { rows: [record] } = await pool.query<StoredVersion & Stream>(`
    SELECT v.id, v.device, v.parent_id AS parent, v.created_at AS "createdAt", v.published,
      v.object_id AS "objectId", v.fingerprint, stream.generation, stream.head_id AS head
    FROM cloud_save_streams AS stream
    JOIN accounts AS account ON account.id = stream.account_id
    JOIN cloud_save_versions AS v USING (account_id, game_id, slot)
    WHERE account.profile_id = $1 AND (stream.game_id, stream.slot, v.id) = ($2, $3, $4)
  `, [scope.profileId, scope.gameId, scope.slot, input.id]);
  if (!record) return null;
  const stream = { generation: record.generation, head: record.head };
  if (input.generation !== stream.generation) return { status: 'generation_changed', ...stream };
  const { generation, head, ...previous } = record;
  return previousResult(previous, uploadFingerprint(input, manifest), stream);
}

export async function uploadCloudSave(pool: Pool, store: SaveStorage, scope: SaveScope, input: VersionInput,
  save: NonNullable<ReturnType<typeof prepareSave>>,
) {
  const fingerprint = uploadFingerprint(input, save.manifest);
  const objectId = randomUUID();
  // Persist the cleanup record before sending bytes. A crashed publisher leaves a collectible object.
  await pool.query(`INSERT INTO cloud_save_objects (id, manifest, size_bytes) VALUES ($1, $2, $3)`,
    [objectId, JSON.stringify(save.manifest), save.bytes.length]);
  return changeStream(pool, scope, async (client, owner, stream) => {
    if (input.generation !== stream.generation) return { status: 'generation_changed', ...stream };
    const previous = await lookupVersion(client, owner, input.id);
    if (previous) return previousResult(previous, fingerprint, stream);
    if (input.baseRevision && !await lookupVersion(client, owner, input.baseRevision))
      return { status: 'base_not_found', ...stream };
    if (!await hasSaveQuota(client, owner, save.bytes.length)) return { status: 'quota_exceeded', ...stream };

    const { rowCount } = await client.query(`
      UPDATE cloud_save_objects SET cleanup_after = NULL WHERE id = $1 AND cleanup_after > now()
    `, [objectId]);
    if (rowCount !== 1) throw new Error('Save staging record expired');
    await store.put(objectId, save.bytes);
    return writeVersion(client, owner, stream, input, objectId, fingerprint, input.baseRevision === stream.head);
  });
}

export function restoreCloudSave(pool: Pool, scope: SaveScope, input: VersionInput & { sourceRevision: string }) {
  const fingerprint = sha256(JSON.stringify(['restore', input.generation, input.baseRevision, input.device, input.sourceRevision]));
  return changeStream(pool, scope, async (client, owner, stream) => {
    if (input.generation !== stream.generation) return { status: 'generation_changed', ...stream };
    const previous = await lookupVersion(client, owner, input.id);
    if (previous) return previousResult(previous, fingerprint, stream);
    if (input.baseRevision !== stream.head) return { status: 'head_changed', ...stream };
    const source = await lookupVersion(client, owner, input.sourceRevision);
    if (!source?.objectId) return { status: 'not_found' };
    if (!await hasSaveQuota(client, owner, 0)) return { status: 'quota_exceeded', ...stream };
    return writeVersion(client, owner, stream, input, source.objectId, fingerprint, true);
  });
}

export function removeCloudSaveVersion(pool: Pool, scope: SaveScope, id: string, generation: string | null) {
  return changeStream(pool, scope, async (client, owner, stream) => {
    if (generation !== stream.generation) return { status: 'generation_changed', ...stream };
    if (id === stream.head) return { status: 'head_changed', ...stream };
    const { rowCount } = await client.query(`
      UPDATE cloud_save_versions SET object_id = NULL WHERE (account_id, game_id, slot, id) = ($1, $2, $3, $4)
    `, [...owner, id]);
    return { status: rowCount === 1 ? 'deleted' : 'not_found' };
  });
}

export function clearCloudSaves(pool: Pool, scope: SaveScope, input: SaveBase & { requestId: string }) {
  return changeStream(pool, scope, async (client, owner, stream) => {
    const { rows: [previous] } = await client.query<{ last_clear_request: string | null }>(`
      SELECT last_clear_request FROM cloud_save_streams WHERE (account_id, game_id, slot) = ($1, $2, $3)
    `, owner);
    if (previous?.last_clear_request === input.requestId) return { status: 'cleared', ...stream };
    if (input.generation !== stream.generation) return { status: 'generation_changed', ...stream };
    if (input.baseRevision !== stream.head) return { status: 'head_changed', ...stream };
    const generation = randomUUID();
    await client.query(`
      INSERT INTO cloud_save_streams (account_id, game_id, slot, generation, last_clear_request) VALUES ($1, $2, $3, $4, $5)
      ON CONFLICT (account_id, game_id, slot) DO UPDATE SET
        generation = EXCLUDED.generation, last_clear_request = EXCLUDED.last_clear_request, head_id = NULL
    `, [...owner, generation, input.requestId]);
    await client.query('DELETE FROM cloud_save_versions WHERE (account_id, game_id, slot) = ($1, $2, $3)', owner);
    return { status: 'cleared', generation, head: null };
  });
}

export async function collectCloudSaveObjects(pool: Pool, store: SaveStorage, limit = 100) {
  let deleted = 0;
  while (deleted < limit) {
    const client = await pool.connect();
    try {
      await client.query('BEGIN');
      const { rows: [object] } = await client.query<{ id: string }>(`
        SELECT id FROM cloud_save_objects WHERE cleanup_after <= now()
        ORDER BY cleanup_after LIMIT 1 FOR UPDATE SKIP LOCKED
      `);
      if (object) {
        await store.remove(object.id);
        await client.query('DELETE FROM cloud_save_objects WHERE id = $1', [object.id]);
      }
      await client.query('COMMIT');
      if (!object) break;
      deleted++;
    } catch (error) {
      await client.query('ROLLBACK');
      throw error;
    } finally {
      client.release();
    }
  }
  return deleted;
}
