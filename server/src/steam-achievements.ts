import type { FastifyInstance } from 'fastify';
import type { createSteamRarityLookup } from './steam-rarity.js';

type Achievement = { id: string; name: string; description: string; hidden: boolean };
type Language = 'english' | 'russian';
type Snapshot = { achievements: Achievement[]; fetchedAt: number };
type CatalogResult =
  | { status: 'available' | 'stale'; achievements: Achievement[]; updatedAt: string }
  | { status: 'unavailable' | 'not_supported' };

const freshFor = 6 * 60 * 60 * 1000;
const retainFor = 7 * 24 * 60 * 60 * 1000;
const appIdPattern = /^[1-9][0-9]{0,9}$/;

function validAppId(value: string) {
  return appIdPattern.test(value) && Number(value) <= 0xffffffff;
}

function object(value: unknown): Record<string, unknown> | undefined {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
}

function decodeCatalog(value: unknown): Achievement[] | undefined {
  const game = object(object(value)?.game);
  if (!game || typeof game.gameName !== 'string' || !game.gameName.trim()) return;
  const stats = object(game.availableGameStats);
  if (game.availableGameStats !== undefined && !stats) return;
  const rows = stats?.achievements === undefined ? [] : stats.achievements;
  if (!Array.isArray(rows) || rows.length > 10_000) return;

  const achievements = new Map<string, Achievement>();
  for (const row of rows) {
    const item = object(row);
    if (!item || typeof item.name !== 'string' || !item.name.trim() || item.name.length > 250
        || (item.hidden !== 0 && item.hidden !== 1)) return;
    const hidden = item.hidden === 1;
    const achievement = {
      id: item.name,
      name: hidden ? '' : (typeof item.displayName === 'string' && item.displayName.trim() ? item.displayName : item.name).slice(0, 250),
      description: !hidden && typeof item.description === 'string' ? item.description.slice(0, 2000) : '',
      hidden,
    };
    if (achievements.has(achievement.id)) return;
    achievements.set(achievement.id, achievement);
  }
  return [...achievements.values()];
}

export function createSteamAchievementCatalog({
  key, appIds, request = fetch, clock = Date.now,
}: {
  key: string;
  appIds: ReadonlySet<string>;
  request?: typeof fetch;
  clock?: () => number;
}) {
  const snapshots = new Map<string, Snapshot>();
  const pending = new Map<string, Promise<CatalogResult>>();
  const retryAfter = new Map<string, number>();
  let throttledUntil = 0;

  function result(snapshot: Snapshot, status: 'available' | 'stale'): CatalogResult {
    return { status, achievements: snapshot.achievements, updatedAt: new Date(snapshot.fetchedAt).toISOString() };
  }

  async function refresh(appId: string, language: Language, cacheKey: string): Promise<CatalogResult> {
    try {
      const url = new URL('https://api.steampowered.com/ISteamUserStats/GetSchemaForGame/v2/');
      url.searchParams.set('key', key);
      url.searchParams.set('appid', appId);
      url.searchParams.set('l', language);
      const response = await request(url, {
        redirect: 'error',
        signal: AbortSignal.timeout(4500),
      });
      if (response.status === 429) {
        const delay = response.headers.get('retry-after') ?? '';
        const seconds = /^\d+$/.test(delay) ? Number(delay) : (Date.parse(delay) - clock()) / 1000;
        throttledUntil = Math.max(throttledUntil, clock() + (Number.isFinite(seconds) && seconds > 0 ? seconds : 60) * 1000);
      }
      const achievements = response.ok ? decodeCatalog(await response.json()) : undefined;
      if (achievements) {
        const snapshot = { achievements, fetchedAt: clock() };
        snapshots.set(cacheKey, snapshot);
        retryAfter.delete(cacheKey);
        return result(snapshot, 'available');
      }
    } catch {
      // Requests carry a provider credential. Keep upstream errors out of client responses and logs.
    }
    retryAfter.set(cacheKey, clock() + 60_000);
    return cachedFallback(cacheKey);
  }

  function cachedFallback(cacheKey: string): CatalogResult {
    const snapshot = snapshots.get(cacheKey);
    if (snapshot && clock() - snapshot.fetchedAt < retainFor) return result(snapshot, 'stale');
    snapshots.delete(cacheKey);
    return { status: 'unavailable' };
  }

  return async (appId: string, language: Language = 'english'): Promise<CatalogResult> => {
    if (!validAppId(appId) || !appIds.has(appId)) return { status: 'not_supported' };
    if (!key) return { status: 'unavailable' };
    const cacheKey = `${appId}:${language}`;
    const snapshot = snapshots.get(cacheKey);
    if (snapshot && clock() - snapshot.fetchedAt < freshFor) return result(snapshot, 'available');
    const existing = pending.get(cacheKey);
    if (existing) return existing;
    if (clock() < Math.max(throttledUntil, retryAfter.get(cacheKey) ?? 0)) return cachedFallback(cacheKey);
    const request = refresh(appId, language, cacheKey).finally(() => pending.delete(cacheKey));
    pending.set(cacheKey, request);
    return request;
  };
}

export function configuredSteamAchievementCatalog(env: NodeJS.ProcessEnv) {
  const appIds = new Set((env.STEAM_ACHIEVEMENT_APPS ?? '').split(',').map(value => value.trim()).filter(Boolean));
  if ([...appIds].some(id => !validAppId(id))) throw new Error('Invalid STEAM_ACHIEVEMENT_APPS');
  return createSteamAchievementCatalog({ key: env.STEAM_WEB_API_KEY?.trim() ?? '', appIds });
}

export function registerSteamAchievements(app: FastifyInstance, lookup: ReturnType<typeof createSteamAchievementCatalog>,
  rarity?: ReturnType<typeof createSteamRarityLookup>,
) {
  app.get<{ Params: { appId: string }; Querystring: { lang?: Language } }>('/v1/achievements/steam/:appId', {
    schema: {
      params: { type: 'object', required: ['appId'], properties: { appId: { type: 'string', pattern: appIdPattern.source } } },
      querystring: { type: 'object', properties: { lang: { type: 'string', enum: ['english', 'russian'] } } },
      response: { 200: {
        type: 'object',
        required: ['status'],
        properties: {
          status: { type: 'string', enum: ['available', 'stale', 'unavailable', 'not_supported'] },
          updatedAt: { type: 'string', format: 'date-time' },
          rarityUpdatedAt: { type: 'string', format: 'date-time' },
          rarity: { type: 'object', additionalProperties: {
            type: 'object', required: ['percent', 'points'],
            properties: { percent: { type: 'number' }, points: { type: 'integer' } },
          } },
          achievements: { type: 'array', items: {
            type: 'object',
            required: ['id', 'name', 'description', 'hidden'],
            properties: { id: { type: 'string' }, name: { type: 'string' }, description: { type: 'string' }, hidden: { type: 'boolean' } },
          } },
        },
      } },
    },
  }, async (request, reply) => {
    const [result, scores] = await Promise.all([
      lookup(request.params.appId, request.query.lang), rarity?.(request.params.appId),
    ]);
    return reply.header('cache-control', 'private, max-age=0').send(scores ? { ...result, ...scores } : result);
  });
}
