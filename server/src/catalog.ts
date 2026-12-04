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
