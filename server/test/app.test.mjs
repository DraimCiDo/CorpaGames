import assert from 'node:assert/strict';
import { test } from 'node:test';
import { buildApp } from '../dist/app.js';

test('liveness and OpenAPI remain available during a database outage', async (context) => {
  const app = await buildApp({ checkDatabase: async () => { throw new Error('private database details'); } });
  context.after(() => app.close());

  const live = await app.inject('/health/live');
  const ready = await app.inject('/health/ready');
  const openapi = await app.inject('/openapi.json');

  assert.equal(live.statusCode, 200);
  assert.deepEqual(live.json(), { status: 'ok' });
  assert.equal(ready.statusCode, 503);
  assert.deepEqual(ready.json(), { status: 'unavailable' });
  assert.match(ready.headers['x-request-id'], /^[0-9a-f-]{36}$/);
  assert.notEqual(ready.headers['x-request-id'], live.headers['x-request-id']);
  assert.equal(openapi.statusCode, 200);
  assert.ok(openapi.json().paths['/health/ready']);
});

test('readiness reports a recovered database without an API restart', async (context) => {
  let available = false;
  const app = await buildApp({
    checkDatabase: async () => {
      if (!available) throw new Error('offline');
    },
  });
  context.after(() => app.close());

  assert.equal((await app.inject('/health/ready')).statusCode, 503);
  available = true;
  const ready = await app.inject('/health/ready');
  assert.equal(ready.statusCode, 200);
  assert.deepEqual(ready.json(), { status: 'ready' });
});
