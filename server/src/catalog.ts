import type { Pool } from 'pg';

export type GameReference = {
  namespace: string;
  externalId: string;
  editionKey?: string;
};

export type CatalogGame = { id: string; title: string };

export async function resolveCatalogGame(pool: Pool, reference: GameReference): Promise<CatalogGame | null> {
  const { rows } = await pool.query<CatalogGame>(`
    SELECT game.id, game.title
    FROM catalog_game_references AS reference
    JOIN catalog_games AS game ON game.id = reference.game_id
    WHERE reference.namespace = $1 AND reference.external_id = $2 AND reference.edition_key = $3
  `, [reference.namespace, reference.externalId, reference.editionKey ?? '']);
  return rows[0] ?? null;
}

type CatalogMapping = CatalogGame & { references: GameReference[] };

function isRecord(value: unknown): value is Record<string, unknown> {
  return value !== null && typeof value === 'object' && !Array.isArray(value);
}

function isReference(value: unknown): value is GameReference {
  return isRecord(value)
    && typeof value.namespace === 'string'
    && typeof value.externalId === 'string'
    && (value.editionKey === undefined || typeof value.editionKey === 'string');
}

function isMapping(value: unknown): value is CatalogMapping {
  return isRecord(value)
    && typeof value.id === 'string'
    && typeof value.title === 'string'
    && Array.isArray(value.references)
    && value.references.length > 0
    && value.references.every(isReference);
}

export async function applyCatalogMappings(pool: Pool, batch: unknown) {
  if (!Array.isArray(batch) || !batch.every(isMapping)) {
    throw new Error('Expected catalog mappings with id, title and at least one valid reference per game');
  }

  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    for (const game of batch) {
      const entry = await client.query(`INSERT INTO catalog_games (id, title) VALUES ($1, $2)
        ON CONFLICT (id) DO UPDATE SET title = EXCLUDED.title WHERE catalog_games.merged_into IS NULL`, [game.id, game.title]);
      if (entry.rowCount !== 1) {
        throw new Error(`Catalog game was merged. Import against the active game ID: ${game.id}`);
      }
      for (const reference of game.references) {
        const edition = reference.editionKey ?? '';
        const result = await client.query(`INSERT INTO catalog_game_references (namespace, external_id, edition_key, game_id)
          VALUES ($1, $2, $3, $4)
          ON CONFLICT (namespace, external_id, edition_key) DO UPDATE SET game_id = EXCLUDED.game_id
          WHERE catalog_game_references.game_id = EXCLUDED.game_id`, [reference.namespace, reference.externalId, edition, game.id]);
        if (result.rowCount !== 1) {
          throw new Error(`Catalog reference already belongs to a different game: ${reference.namespace}/${reference.externalId} (${edition})`);
        }
      }
    }
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}

export async function resolveCatalogGameById(pool: Pool, gameId: string): Promise<CatalogGame | null> {
  const { rows } = await pool.query<CatalogGame>(`
    SELECT canonical.id, canonical.title
    FROM catalog_games AS requested
    JOIN catalog_games AS canonical ON canonical.id = COALESCE(requested.merged_into, requested.id)
    WHERE requested.id = $1
  `, [gameId]);
  return rows[0] ?? null;
}

export async function mergeCatalogGames(pool: Pool, sourceId: string, targetId: string) {
  const client = await pool.connect();
  try {
    await client.query('BEGIN');
    const { rows } = await client.query<{ id: string; merged_into: string | null }>(`
      SELECT id, merged_into FROM catalog_games WHERE id IN ($1, $2) ORDER BY id FOR UPDATE
    `, [sourceId, targetId]);
    const source = rows.find((row) => row.id === sourceId.toLowerCase());
    const target = rows.find((row) => row.id === targetId.toLowerCase());
    if (!source || !target || source.id === target.id || target.merged_into !== null) {
      throw new Error('Merge requires two different games and an active target game');
    }
    if (source.merged_into === target.id) {
      await client.query('COMMIT');
      return;
    }
    if (source.merged_into !== null) {
      throw new Error('Source game was already merged into a different game');
    }
    await client.query('UPDATE catalog_game_references SET game_id = $2 WHERE game_id = $1', [source.id, target.id]);
    await client.query('UPDATE catalog_games SET merged_into = $2 WHERE id = $1 OR merged_into = $1', [source.id, target.id]);
    await client.query('COMMIT');
  } catch (error) {
    await client.query('ROLLBACK');
    throw error;
  } finally {
    client.release();
  }
}
