import { achievementPoints } from './reward-policy.js';

type Rarity = { percent: number; points: number };
type Rarities = Record<string, Rarity>;
type Snapshot = { rarity: Rarities; rarityUpdatedAt: string };

const freshFor = 6 * 60 * 60 * 1000;
const retainFor = 7 * 24 * 60 * 60 * 1000;

export function createSteamRarityLookup(request = fetch, clock = Date.now) {
  const cache = new Map<string, { snapshot?: Snapshot; freshUntil: number; expiresAt: number }>();
  const pending = new Map<string, Promise<Snapshot | undefined>>();
  let throttledUntil = 0;

  return async (appId: string): Promise<Snapshot | undefined> => {
    if (!/^[1-9][0-9]{0,9}$/.test(appId) || Number(appId) > 0xffffffff) return;
    const now = clock();
    const snapshot = cache.get(appId);
    const fallback = snapshot && now < snapshot.expiresAt ? snapshot.snapshot : undefined;
    if (snapshot && now < snapshot.freshUntil) return fallback;
    const existing = pending.get(appId);
    if (existing) return existing;
    if (now < throttledUntil || pending.size >= 8) return fallback;

    const refresh = (async () => {
      try {
        const url = new URL('https://api.steampowered.com/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v2/');
        url.searchParams.set('gameid', appId);
        const reply = await request(url, { redirect: 'error', signal: AbortSignal.timeout(4500) });
        if (reply.status === 429) throttledUntil = clock() + 60_000;
        const rows: unknown = reply.ok ? (await reply.json())?.achievementpercentages?.achievements : undefined;
        if (Array.isArray(rows) && rows.length <= 10_000) {
          const values: Rarities = Object.create(null);
          for (const row of rows) {
            const percent = typeof row?.percent === 'string' && /^\d+(?:\.\d+)?$/.test(row.percent)
              ? Number(row.percent) : row?.percent;
            if (!row || typeof row.name !== 'string' || row.name.length < 1 || row.name.length > 250
                || typeof percent !== 'number' || !Number.isFinite(percent) || percent < 0 || percent > 100)
              continue;
            values[row.name] = { percent, points: achievementPoints(percent) };
          }
          const fetchedAt = clock();
          const result = { rarity: values, rarityUpdatedAt: new Date(fetchedAt).toISOString() };
          cache.delete(appId);
          cache.set(appId, { snapshot: result, freshUntil: fetchedAt + freshFor, expiresAt: fetchedAt + retainFor });
          if (cache.size > 128) cache.delete(cache.keys().next().value!);
          return result;
        }
      } catch {
        // A temporary provider failure leaves a dated snapshot usable.
      }
      cache.delete(appId);
      cache.set(appId, { snapshot: fallback, freshUntil: clock() + 60_000, expiresAt: snapshot?.expiresAt ?? 0 });
      if (cache.size > 128) cache.delete(cache.keys().next().value!);
      return fallback;
    })().finally(() => pending.delete(appId));
    pending.set(appId, refresh);
    return refresh;
  };
}
