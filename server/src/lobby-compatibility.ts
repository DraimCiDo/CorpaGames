import type { Pool } from 'pg';
import { lobbyModes } from './lobbies.js';
import { readLobbyDeclarations } from './lobby-declarations.js';

type Entry = {
  gameId: string; mode: string; edition: string; store: string; platform: string; build: string;
  runtime: string; status: string; instructions: string; evidenceUrl: string;
  testedAt?: string; crossplayGroup?: string; adapter?: string; steamAppId?: string;
  installations?: { sourceId: string; entryId: string; version: string; file: string; sha256: string }[];
};

const text = (value: unknown, max: number, empty = false): value is string =>
  typeof value === 'string' && value === value.trim() && (empty || value.length > 0)
  && value.length <= max && !/[\x00-\x1f\x7f]/.test(value);

function validInstallations(value: unknown): boolean {
  return value === undefined || (Array.isArray(value) && value.length <= 20 && value.every(item =>
    item && typeof item === 'object' && text(item.sourceId, 100) && text(item.entryId, 1000)
    && text(item.version, 100, item.sourceId !== 'steam-import') && text(item.file, 1000)
    && !item.file.includes('\\') && !item.file.includes(':') && !item.file.startsWith('/')
    && item.file.split('/').every((part: string) => part.length > 0 && part !== '.' && part !== '..')
    && typeof item.sha256 === 'string' && item.sha256.length === 64 && /^[a-f0-9]{64}$/.test(item.sha256)));
}

function validEntry(value: unknown): value is Entry {
  if (!value || typeof value !== 'object') return false;
  const entry = value as Entry;
  if (!validInstallations(entry.installations)) return false;
  if ((entry.steamAppId !== undefined && !text(entry.steamAppId, 10))
    || (entry.adapter !== undefined && !['manual', 'steam_lobby'].includes(entry.adapter))
    || (entry.adapter === 'steam_lobby' && (entry.store !== 'steam' || entry.runtime !== 'steam'
      || !['online_coop', 'online_multiplayer'].includes(entry.mode)
      || !text(entry.steamAppId, 10) || !/^[1-9][0-9]{0,9}$/.test(entry.steamAppId)
      || BigInt(entry.steamAppId) > 4294967295n || !entry.installations?.length
      || entry.installations.some(item => item.sourceId !== 'steam-import' || item.entryId !== 'steam-import-' + entry.steamAppId)))
    || !validInstallations(entry.installations) || !text(entry.gameId, 36) || !/^[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(entry.gameId)
    || !lobbyModes.includes(entry.mode as typeof lobbyModes[number])
    || !text(entry.edition, 100) || !text(entry.build, 100) || !text(entry.runtime, 100)
    || !['steam', 'epic', 'xbox', 'standalone'].includes(entry.store)
    || !['windows', 'linux', 'steamdeck'].includes(entry.platform)
    || !['pending', 'manual', 'incompatible'].includes(entry.status)
    || !text(entry.instructions, 4000, entry.status !== 'manual') || !text(entry.evidenceUrl, 2000)
    || (entry.crossplayGroup !== undefined && !text(entry.crossplayGroup, 100, true))) return false;
  try {
    const url = new URL(entry.evidenceUrl);
    if (url.protocol !== 'https:' || !url.hostname || url.username || url.password) return false;
  } catch { return false; }
  if (entry.testedAt !== undefined && (!text(entry.testedAt, 30)
    || !/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(\.\d{3})?Z$/.test(entry.testedAt)
    || !Number.isFinite(Date.parse(entry.testedAt)) || Date.parse(entry.testedAt) > Date.now())) return false;
  return entry.status !== 'manual' || entry.testedAt !== undefined;
}

export async function importLobbyCompatibility(pool: Pool, input: unknown) {
  if (!Array.isArray(input) || !input.every(validEntry)) throw new Error('Invalid lobby compatibility records');
  const entries = input.map(entry => ({ ...entry, gameId: entry.gameId.toLowerCase() }));
  const keys = entries.map(entry => JSON.stringify([entry.gameId, entry.mode, entry.edition, entry.store,
    entry.platform, entry.build, entry.runtime]));
  if (new Set(keys).size !== keys.length) throw new Error('Duplicate lobby compatibility record');
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const gameIds = [...new Set(entries.map(entry => entry.gameId))].sort();
    for (const id of gameIds) {
      const game = await client.query('SELECT id FROM catalog_games WHERE id = $1 AND merged_into IS NULL FOR UPDATE', [id]);
      if (!game.rowCount) throw new Error('Compatibility requires an active canonical game ID');
    }
    for (const entry of entries) {
      await client.query(`INSERT INTO catalog_lobby_compatibility
        (game_id, mode, edition, store, platform, build, runtime, status, instructions, evidence_url, tested_at, crossplay_group, installations, adapter, steam_app_id)
        VALUES ($1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13,$14,$15)
        ON CONFLICT (game_id, mode, edition, store, platform, build, runtime) DO UPDATE SET
          status = EXCLUDED.status, instructions = EXCLUDED.instructions, evidence_url = EXCLUDED.evidence_url,
          tested_at = EXCLUDED.tested_at, crossplay_group = EXCLUDED.crossplay_group, installations = EXCLUDED.installations, adapter = EXCLUDED.adapter, steam_app_id = EXCLUDED.steam_app_id`,
      [entry.gameId, entry.mode, entry.edition, entry.store, entry.platform, entry.build, entry.runtime,
        entry.status, entry.instructions, entry.evidenceUrl, entry.testedAt ?? null, entry.crossplayGroup ?? '', JSON.stringify(entry.installations ?? []), entry.adapter ?? 'manual', entry.steamAppId ?? '']);
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally { client.release(); }
}

export async function readLobbyCompatibility(pool: Pool, gameId: string) {
  const { rows } = await pool.query(`SELECT mode, edition, store, platform, build, runtime, status, instructions,
    evidence_url AS "evidenceUrl", tested_at AS "testedAt", crossplay_group AS "crossplayGroup", installations, adapter, steam_app_id AS "steamAppId"
    FROM catalog_lobby_compatibility JOIN catalog_games ON id = game_id
    WHERE game_id = $1 AND merged_into IS NULL
    ORDER BY mode, edition, store, platform, build, runtime LIMIT 200`, [gameId]);
  return { entries: rows, declarations: await readLobbyDeclarations(pool, gameId) };
}
