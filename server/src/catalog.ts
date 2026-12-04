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
      await client.query(`INSERT INTO catalog_games (id, title) VALUES ($1, $2)
        ON CONFLICT (id) DO UPDATE SET title = EXCLUDED.title`, [game.id, game.title]);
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
