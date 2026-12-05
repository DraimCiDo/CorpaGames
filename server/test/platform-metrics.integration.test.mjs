import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import fastify from 'fastify';
import pg from 'pg';
import { migrateDatabase } from '../dist/database.js';
import { recordDownloadCompletions } from '../dist/download-events.js';
import { recordPlayTime } from '../dist/play-time.js';
import { registerPlatformMetrics } from '../dist/platform-metrics.js';
import { refreshLauncherPresence } from '../dist/profile-activity.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('public metrics count distinct active accounts, union play time by account, and deduplicate download jobs', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query('CREATE SCHEMA ' + schema);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const app = fastify();
  let time = 0;
  registerPlatformMetrics(app, pool, () => time);
  context.after(async () => {
    await app.close();
    await pool.end();
    await admin.query('DROP SCHEMA ' + schema + ' CASCADE');
    await admin.end();
  });
  await migrateDatabase(pool);
  const get = async () => {
    const response = await app.inject('/v1/platform-metrics');
    assert.equal(response.statusCode, 200);
    return response.json();
  };
  const totals = ({ online, accounts, playTimeMilliseconds, downloads }) => [online, accounts, playTimeMilliseconds, downloads];

  assert.deepEqual(totals(await get()), [0, 0, 0, 0]);
  const { rows: [alice, bob] } = await pool.query(
    "INSERT INTO accounts (issuer, subject) VALUES ('test', 'alice'), ('test', 'bob') RETURNING id, profile_id",
  );
  const firstDevice = Buffer.alloc(32, 1);
  const secondDevice = Buffer.alloc(32, 2);
  const expiredDevice = Buffer.alloc(32, 3);
  const inactiveDevice = Buffer.alloc(32, 4);
  await pool.query(`INSERT INTO account_sessions (token_hash, account_id, expires_at) VALUES
    ($1, $5, now() + interval '1 hour'), ($2, $5, now() + interval '1 hour'),
    ($3, $6, now() - interval '1 second'), ($4, $6, now() + interval '1 hour')`,
  [firstDevice, secondDevice, expiredDevice, inactiveDevice, alice.id, bob.id]);
  assert.equal(await refreshLauncherPresence(pool, firstDevice, null), true);
  assert.equal(await refreshLauncherPresence(pool, secondDevice, null), true);
  assert.equal(await refreshLauncherPresence(pool, expiredDevice, null), false);
  await pool.query("INSERT INTO launcher_presence (session_hash, updated_at) VALUES ($1, now()), ($2, now() - interval '91 seconds')",
    [expiredDevice, inactiveDevice]);

  const { rows: [game, other] } = await pool.query("INSERT INTO catalog_games (title) VALUES ('One'), ('Two') RETURNING id");
  const startedAtMs = Date.now() - 60_000;
  const interval = (gameId, offset = 0) => ({ sessionId: randomUUID(), ordinal: 0, gameId, startedAtMs: startedAtMs + offset, durationMs: 20_000 });
  const first = interval(game.id);
  await recordPlayTime(pool, alice.profile_id, [first, interval(other.id, 10_000)]);
  await recordPlayTime(pool, alice.profile_id, [first]);
  await recordPlayTime(pool, bob.profile_id, [interval(game.id)]);
  const event = { id: randomUUID(), occurredAt: new Date().toISOString() };
  await recordDownloadCompletions(pool, [event, event]);
  assert.deepEqual(totals(await get()), [0, 0, 0, 0]);

  time += 15_000;
  const live = await get();
  assert.deepEqual(totals(live), [1, 2, 50_000, 1]);
  assert.ok(new Date(live.startedAt) <= new Date(live.updatedAt));
  assert.deepEqual(Object.keys(live).sort(), ['accounts', 'downloads', 'online', 'playTimeMilliseconds', 'startedAt', 'updatedAt']);

  await pool.query("UPDATE launcher_presence SET updated_at = now() - interval '91 seconds' WHERE session_hash = $1", [firstDevice]);
  await pool.query('DELETE FROM account_sessions WHERE token_hash = $1', [secondDevice]);
  await recordDownloadCompletions(pool, [event, { ...event, id: randomUUID() }]);
  time += 15_000;
  assert.deepEqual(totals(await get()), [0, 2, 50_000, 2]);
});
