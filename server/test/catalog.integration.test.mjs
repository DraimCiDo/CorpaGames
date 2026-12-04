import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { resolveCatalogGame } from '../dist/catalog.js';
import { checkDatabase, migrateDatabase } from '../dist/database.js';

const connectionString = process.env.TEST_DATABASE_URL;

test('catalog migration and resolution with PostgreSQL', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async (context) => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const app = await buildApp({
    checkDatabase: () => checkDatabase(pool),
    resolveGame: (reference) => resolveCatalogGame(pool, reference),
  });

  await admin.query(`CREATE SCHEMA ${schema}`);
  context.after(async () => {
    await app.close();
    await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`);
    await admin.end();
  });

  assert.equal((await app.inject('/health/ready')).statusCode, 503);
  await Promise.all([migrateDatabase(pool), migrateDatabase(pool)]);
  assert.equal((await app.inject('/health/ready')).statusCode, 200);
  const { rows: [standard, separateEdition] } = await pool.query(`INSERT INTO catalog_games (title)
    VALUES ('Standard'), ('Standalone edition') RETURNING id, title`);
  await pool.query(`INSERT INTO catalog_game_references (namespace, external_id, edition_key, game_id)
    VALUES ('steam', '123', '', $1), ('igruha', 'offer-456', '', $1), ('igruha', 'offer-456', 'standalone', $2)`,
  [standard.id, separateEdition.id]);

  assert.deepEqual((await app.inject('/v1/catalog/references/steam/123')).json(), standard);
  assert.deepEqual((await app.inject('/v1/catalog/references/igruha/offer-456')).json(), standard);
  const edition = await app.inject('/v1/catalog/references/igruha/offer-456?editionKey=standalone');
  assert.deepEqual(edition.json(), separateEdition);
  assert.equal((await app.inject('/v1/catalog/references/igruha/offer-456?editionKey=unknown')).statusCode, 404);

  await assert.rejects(pool.query(`INSERT INTO catalog_game_references (namespace, external_id, game_id)
    VALUES ('steam', '123', $1)`, [separateEdition.id]), { code: '23505' });
  await migrateDatabase(pool);
  assert.deepEqual((await app.inject('/v1/catalog/references/steam/123')).json(), standard);
  await pool.query("UPDATE platform_migrations SET checksum = 'changed'");
  await assert.rejects(migrateDatabase(pool), /migration history does not match/);
});
