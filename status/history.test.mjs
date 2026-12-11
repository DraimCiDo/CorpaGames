import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import test from 'node:test';
import { History, minute } from './history.mjs';
import { renderPage } from './page.mjs';

const working = { website: 'up', api: 'up', database: 'up' };
const now = Date.parse('2026-12-04T12:00:00Z');

test('counts measured checks inside 30 UTC days and distinguishes missing results', () => {
  const history = new History(':memory:');
  history.record(working, Date.parse('2026-11-04T23:59:00Z'));
  history.record(working, Date.parse('2026-11-05T00:00:00Z'));
  history.record({ website: 'up', api: 'up', database: 'down' }, now - minute);
  history.record({ website: 'down', api: 'down', database: 'unknown' }, now);
  const { checkedAt, services } = history.snapshot(now);
  assert.equal(checkedAt, '2026-12-04T12:00:00.000Z');
  assert.equal(services[0].history.length, 30);
  assert.equal(services[0].history[0].date, '2026-11-05');
  assert.equal(services[0].checks, 3);
  assert.equal(services[0].uptime, 200 / 3);
  assert.equal(services[0].state, 'down');
  assert.equal(services[0].history[1].uptime, null);
  assert.equal(services[2].uptime, 50);
  assert.equal(services[2].state, 'unknown');
  assert.equal(services[2].history.at(-1).unknown, 1);
  assert.equal(history.snapshot(now + 2 * minute).services[0].state, 'unknown');
  history.close();
});

test('retains history upon reopening and counts at most one sample per minute', () => {
  const directory = mkdtempSync(join(tmpdir(), 'corpagames-status-'));
  const filename = join(directory, 'checks.sqlite');
  try {
    let history = new History(filename);
    history.record(working, now - minute);
    history.record(working, now);
    history.close();
    history = new History(filename);
    history.record({ ...working, api: 'down' }, now + 1000);
    const snapshot = history.snapshot(now + 1000);
    assert.equal(snapshot.services[1].checks, 2);
    assert.equal(snapshot.services[1].uptime, 50);
    assert.match(renderPage(snapshot), /Есть недоступные сервисы/);
    history.close();
  } finally {
    rmSync(directory, { recursive: true, force: true });
  }
});
