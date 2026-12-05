import { DatabaseSync } from 'node:sqlite';
import { services } from './checks.mjs';

export const minute = 60_000;
const minutesPerDay = 24 * 60;
const day = minutesPerDay * minute;
const days = 30;

function uptime(up, down) {
  return up + down === 0 ? null : up * 100 / (up + down);
}

export class History {
  constructor(filename) {
    this.db = new DatabaseSync(filename);
    this.db.exec(`
      CREATE TABLE IF NOT EXISTS samples (
        minute INTEGER PRIMARY KEY,
        checked_at INTEGER NOT NULL,
        website TEXT NOT NULL CHECK (website IN ('up', 'down', 'unknown')),
        api TEXT NOT NULL CHECK (api IN ('up', 'down', 'unknown')),
        database TEXT NOT NULL CHECK (database IN ('up', 'down', 'unknown'))
      ) STRICT;
    `);
  }

  record(results, now = Date.now()) {
    this.db.prepare(`
      INSERT INTO samples (minute, checked_at, website, api, database) VALUES (?, ?, ?, ?, ?)
      ON CONFLICT (minute) DO UPDATE SET checked_at = excluded.checked_at,
        website = excluded.website, api = excluded.api, database = excluded.database
    `).run(Math.floor(now / minute), now, results.website, results.api, results.database);
    this.db.prepare('DELETE FROM samples WHERE minute < ?').run((Math.floor(now / day) - days + 1) * minutesPerDay);
  }

  snapshot(now = Date.now()) {
    const first = Math.floor(now / day) - days + 1;
    const rows = this.db.prepare('SELECT * FROM samples WHERE minute BETWEEN ? AND ? ORDER BY minute')
      .all(first * minutesPerDay, Math.floor(now / minute));
    const last = rows.at(-1);
    const fresh = last && now - last.checked_at < 2 * minute;
    return {
      checkedAt: last ? new Date(last.checked_at).toISOString() : null,
      services: services.map((service) => {
        const history = Array.from({ length: days }, (_, index) => ({
          date: new Date((first + index) * day).toISOString().slice(0, 10),
          up: 0, down: 0, unknown: 0,
        }));
        for (const row of rows) {
          const index = Math.floor(row.minute / minutesPerDay) - first;
          history[index][row[service.id]] += 1;
        }
        const up = history.reduce((total, entry) => total + entry.up, 0);
        const down = history.reduce((total, entry) => total + entry.down, 0);
        return {
          ...service, state: fresh ? last[service.id] : 'unknown',
          uptime: uptime(up, down), checks: up + down,
          history: history.map((entry) => ({ ...entry, uptime: uptime(entry.up, entry.down) })),
        };
      }),
    };
  }

  close() {
    this.db.close();
  }
}
