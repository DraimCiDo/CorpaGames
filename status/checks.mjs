export const services = [
  { id: 'website', name: 'Сайт', description: 'Главная страница CorpaGames' },
  { id: 'api', name: 'API лаунчера', description: 'Ответ серверного приложения' },
  { id: 'database', name: 'PostgreSQL', description: 'Подключение API к базе аккаунтов' },
];

async function probe(url, matches) {
  try {
    const response = await fetch(url, { signal: AbortSignal.timeout(4500), redirect: 'error' });
    return await matches(response);
  } catch {
    return 'unknown';
  }
}

async function currentDatabaseStatus(response) {
  const { status } = await response.json();
  if (response.status === 200 && status === 'ready') return 'up';
  if (response.status === 503 && status === 'unavailable') return 'down';
  return 'unknown';
}

export async function checkServices(webOrigin, apiOrigin) {
  const [website, api, database] = await Promise.all([
    probe(new URL('/', webOrigin), async (response) => {
      const expected = response.ok && response.headers.get('content-type')?.includes('text/html')
        && (await response.text()).includes('CorpaGames');
      return expected ? 'up' : 'down';
    }),
    probe(new URL('/health/live', apiOrigin), async (response) =>
      response.ok && (await response.json()).status === 'ok' ? 'up' : 'down'),
    probe(new URL('/health/ready', apiOrigin), currentDatabaseStatus),
  ]);
  return { website: website === 'up' ? 'up' : 'down', api: api === 'up' ? 'up' : 'down', database };
}
