import type { Pool } from 'pg';
import { lobbyModes } from './lobbies.js';

export type LobbyDeclaration = {
  mode: string; edition: string; store: string; platform: string; publisher: string;
  evidenceUrl: string; recordedAt: string; crossplay?: string;
};

const text = (value: unknown, max: number, empty = false): value is string =>
  typeof value === 'string' && value === value.trim() && (empty || value.length > 0)
  && value.length <= max && !/[\p{Cc}\p{Cf}\p{Cs}]/u.test(value);

export function validLobbyDeclarations(value: unknown, modes: string[]): value is LobbyDeclaration[] {
  const keys = new Set<string>();
  return Array.isArray(value) && value.length <= 64 && value.every((entry) => {
    if (!entry || typeof entry !== 'object'
      || Object.keys(entry).some(key => !['mode', 'edition', 'store', 'platform', 'publisher', 'evidenceUrl', 'recordedAt', 'crossplay'].includes(key))
      || !lobbyModes.includes(entry.mode) || !modes.includes(entry.mode)
      || !text(entry.edition, 100) || !text(entry.publisher, 100)
      || !['steam', 'epic', 'xbox', 'standalone'].includes(entry.store)
      || !['windows', 'linux', 'steamdeck'].includes(entry.platform)
      || !text(entry.evidenceUrl, 2000)
      || (entry.crossplay !== undefined && !text(entry.crossplay, 500, true))
      || !text(entry.recordedAt, 30) || !/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(\.\d{3})?Z$/.test(entry.recordedAt)
      || !Number.isFinite(Date.parse(entry.recordedAt)) || Date.parse(entry.recordedAt) > Date.now()
      || new Date(entry.recordedAt).toISOString().replace('.000Z', 'Z') !== entry.recordedAt.replace('.000Z', 'Z')) return false;
    try {
      const url = new URL(entry.evidenceUrl);
      if (url.protocol !== 'https:' || !url.hostname || url.username || url.password) return false;
    } catch { return false; }
    const key = JSON.stringify([entry.mode, entry.edition, entry.store, entry.platform]);
    if (keys.has(key)) return false;
    keys.add(key);
    return true;
  });
}

export async function readLobbyDeclarations(pool: Pool, gameId: string) {
  const { rows } = await pool.query(`
    SELECT mode, edition, store, platform, publisher, crossplay, evidence_url AS "evidenceUrl", recorded_at AS "recordedAt"
    FROM catalog_lobby_declarations JOIN catalog_games ON id = game_id
    WHERE game_id = $1 AND merged_into IS NULL
    ORDER BY mode, edition, store, platform LIMIT 64
  `, [gameId]);
  return rows;
}
