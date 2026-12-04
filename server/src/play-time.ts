import type { Pool } from 'pg';

export const playTimeSpan = "int8range(play.started_at_ms, play.started_at_ms + play.duration_ms, '[)')";

export type PlayTimeInterval = {
  sessionId: string;
  ordinal: number;
  gameId: string;
  startedAtMs: number;
  durationMs: number;
};

export const playTimeIntervalSchema = {
  type: 'object',
  required: ['sessionId', 'ordinal', 'gameId', 'startedAtMs', 'durationMs'],
  additionalProperties: false,
  properties: {
    sessionId: { type: 'string', format: 'uuid' },
    ordinal: { type: 'integer', minimum: 0, maximum: 2_147_483_647 },
    gameId: { type: 'string', format: 'uuid' },
    startedAtMs: { type: 'integer', minimum: 0, maximum: Number.MAX_SAFE_INTEGER },
    durationMs: { type: 'integer', minimum: 1, maximum: 20_000 },
  },
};

export const playTimeSummarySchema = {
  type: 'object',
  required: ['totalMilliseconds', 'games'],
  properties: {
    totalMilliseconds: { type: 'integer', minimum: 0 },
    games: {
      type: 'array',
      items: {
        type: 'object',
        required: ['gameId', 'title', 'milliseconds'],
        properties: {
          gameId: { type: 'string', format: 'uuid' },
          title: { type: 'string' },
          milliseconds: { type: 'integer', minimum: 0 },
        },
      },
    },
  },
};

export async function recordPlayTime(pool: Pool, profileId: string, intervals: PlayTimeInterval[]) {
  await pool.query(`
    INSERT INTO play_time_intervals (profile_id, session_id, ordinal, game_id, started_at_ms, duration_ms)
    SELECT $1, "sessionId", ordinal, "gameId", "startedAtMs", "durationMs"
    FROM jsonb_to_recordset($2::jsonb) AS events(
      "sessionId" uuid, ordinal integer, "gameId" uuid, "startedAtMs" bigint, "durationMs" integer)
    ORDER BY "sessionId", ordinal
    ON CONFLICT (profile_id, session_id, ordinal) DO NOTHING
  `, [profileId, JSON.stringify(intervals)]);
}

export async function readPlayTime(pool: Pool, profileId: string) {
  const { rows } = await pool.query<{ gameId: string | null; title: string | null; milliseconds: string }>(`
    WITH intervals AS (
      SELECT COALESCE(game.merged_into, game.id) AS game_id,
        ${playTimeSpan} AS span
      FROM play_time_intervals AS play
      JOIN catalog_games AS game ON game.id = play.game_id
      WHERE play.profile_id = $1
    ), grouped AS (
      SELECT game_id, range_agg(span) AS spans
      FROM intervals GROUP BY GROUPING SETS ((game_id), ())
    )
    SELECT grouped.game_id AS "gameId", game.title,
      COALESCE((SELECT sum(upper(part) - lower(part)) FROM unnest(grouped.spans) AS part), 0)::text AS milliseconds
    FROM grouped
    LEFT JOIN catalog_games AS game ON game.id = grouped.game_id
    ORDER BY grouped.game_id NULLS FIRST
  `, [profileId]);

  return {
    totalMilliseconds: Number(rows.find((row) => row.gameId === null)?.milliseconds ?? 0),
    games: rows.flatMap(({ gameId, title, milliseconds }) =>
      gameId && title !== null ? [{ gameId, title, milliseconds: Number(milliseconds) }] : []),
  };
}
