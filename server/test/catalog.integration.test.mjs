import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { applyCatalogMappings, mergeCatalogGames, resolveCatalogGame, resolveCatalogGameById } from '../dist/catalog.js';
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
    resolveGameById: (gameId) => resolveCatalogGameById(pool, gameId),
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
  const standard = { id: randomUUID(), title: 'Standard' };
  const separateEdition = { id: randomUUID(), title: 'Standalone edition' };
  const mappings = [
    { ...standard, references: [{ namespace: 'steam', externalId: '123' }, { namespace: 'igruha', externalId: 'offer-456' }] },
    { ...separateEdition, references: [{ namespace: 'igruha', externalId: 'offer-456', editionKey: 'standalone' }] },
  ];
  await applyCatalogMappings(pool, mappings);
  await applyCatalogMappings(pool, mappings);

  assert.deepEqual((await app.inject('/v1/catalog/references/steam/123')).json(), standard);
  assert.deepEqual((await app.inject('/v1/catalog/references/igruha/offer-456')).json(), standard);
  const edition = await app.inject('/v1/catalog/references/igruha/offer-456?editionKey=standalone');
  assert.deepEqual(edition.json(), separateEdition);
  assert.equal((await app.inject('/v1/catalog/references/igruha/offer-456?editionKey=unknown')).statusCode, 404);

  await assert.rejects(applyCatalogMappings(pool, [{
    id: randomUUID(),
    title: 'Conflicting mapping',
    references: [{ namespace: 'epic', externalId: 'rolled-back' }, { namespace: 'steam', externalId: '123' }],
  }]), /already belongs to a different game/);
  assert.equal((await app.inject('/v1/catalog/references/epic/rolled-back')).statusCode, 404);
  await migrateDatabase(pool);
  assert.deepEqual((await app.inject('/v1/catalog/references/steam/123')).json(), standard);
  const duplicate = { id: randomUUID(), title: 'Duplicate card' };
  const duplicateMapping = { ...duplicate, references: [{ namespace: 'xbox', externalId: 'test-title' }] };
  await applyCatalogMappings(pool, [duplicateMapping]);
  await mergeCatalogGames(pool, duplicate.id, standard.id);
  await mergeCatalogGames(pool, duplicate.id, standard.id);
  await assert.rejects(applyCatalogMappings(pool, [duplicateMapping]), /was merged/);
  assert.deepEqual((await app.inject('/v1/catalog/references/xbox/test-title')).json(), standard);
  assert.deepEqual((await app.inject(`/v1/catalog/games/${duplicate.id}`)).json(), standard);
  const canonical = { id: randomUUID(), title: 'Canonical game' };
  await applyCatalogMappings(pool, [{ ...canonical, references: [{ namespace: 'epic', externalId: 'same-title' }] }]);
  await mergeCatalogGames(pool, standard.id, canonical.id);
  assert.deepEqual((await app.inject(`/v1/catalog/games/${duplicate.id}`)).json(), canonical);
  assert.deepEqual((await app.inject('/v1/catalog/references/steam/123')).json(), canonical);
  assert.deepEqual((await app.inject(`/v1/catalog/games/${separateEdition.id}`)).json(), separateEdition);
  await pool.query("UPDATE platform_migrations SET checksum = 'changed'");
  await assert.rejects(migrateDatabase(pool), /migration history does not match/);
});
