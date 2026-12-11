import assert from 'node:assert/strict';
import { setTimeout } from 'node:timers/promises';
import test from 'node:test';

const origin = process.env.TEST_WEB_ORIGIN;
const [website, api, database] = (process.env.EXPECT_STATUS ?? 'up,up,up').split(',');

test('public status includes current service checks and persistent 30-day history', { skip: !origin }, async () => {
  let snapshot;
  for (let attempt = 0; attempt < 20; attempt++) {
    const response = await fetch(new URL('/status/data.json', origin), { signal: AbortSignal.timeout(3000) }).catch(() => null);
    snapshot = response?.ok ? await response.json() : null;
    if (snapshot?.services.every((service, index) => service.state === [website, api, database][index])) break;
    await setTimeout(1000);
  }
  assert.deepEqual(snapshot?.services.map((service) => service.state), [website, api, database]);
  for (const service of snapshot.services) {
    assert.equal(service.history.length, 30);
    if (service.state !== 'unknown') assert.ok(service.checks > 0);
  }
  const page = await fetch(new URL('/status', origin));
  assert.equal(page.status, 200);
  assert.equal(page.headers.get('cache-control'), 'no-store');
  assert.match(await page.text(), /Статус сервисов/);
  const style = await fetch(new URL('/status/style.css', origin));
  assert.equal(style.status, 200);
});
