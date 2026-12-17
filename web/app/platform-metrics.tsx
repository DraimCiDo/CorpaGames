import { platform } from './platform';

type Metrics = {
  startedAt: string;
  updatedAt: string;
  online: number;
  accounts: number;
  playTimeMilliseconds: number;
  downloads: number;
};

const count = new Intl.NumberFormat('ru-RU');
const hours = new Intl.NumberFormat('ru-RU', { maximumFractionDigits: 2 });
const date = new Intl.DateTimeFormat('ru-RU', { dateStyle: 'medium', timeStyle: 'short', timeZone: 'UTC' });

export default async function PlatformMetrics() {
  const response = await platform('/v1/platform-metrics');
  const metrics = response.ok ? await response.json() as Metrics : null;
  return <section className="surface site-info platform-metrics" aria-labelledby="platform-metrics-title">
    <h2 id="platform-metrics-title">CorpaGames в цифрах</h2>
    {metrics ? <>
      <dl className="metric-grid">
        <div><dt>В лаунчере онлайн</dt><dd data-metric="online">{count.format(metrics.online)}</dd></div>
        <div><dt>Аккаунты</dt><dd data-metric="accounts">{count.format(metrics.accounts)}</dd></div>
        <div><dt>Часы игры</dt><dd data-metric="play-time">{hours.format(metrics.playTimeMilliseconds / 3_600_000)}</dd></div>
        <div><dt>Загрузки игр</dt><dd data-metric="downloads">{count.format(metrics.downloads)}</dd></div>
      </dl>
      <p className="metrics-caption">По событиям, полученным сервером. Данные собираются с <time dateTime={metrics.startedAt}>{date.format(new Date(metrics.startedAt))} UTC</time>.
        Обновлено <time dateTime={metrics.updatedAt}>{date.format(new Date(metrics.updatedAt))} UTC</time>.</p>
    </> : <p className="muted">Статистика временно недоступна.</p>}
  </section>;
}
