import Link from 'next/link';
import { connection } from 'next/server';
import { officialReleases, readStableRelease } from './releases';

export const metadata = { title: 'Скачать' };

const platforms = [
  { id: 'windows', title: 'Windows', requirements: 'Windows 11 x64. Для установки используйте Setup.exe.', action: 'Скачать Setup' },
  { id: 'linux', title: 'Linux', requirements: 'Linux x86_64. AppImage проверяется на Ubuntu 22.04 и Debian 12. Для запуска дайте файлу право на выполнение.', action: 'Скачать AppImage' },
] as const;

export default async function DownloadPage() {
  await connection();
  const release = await readStableRelease();
  return <section className="surface site-info">
    <h1>Скачать CorpaGames</h1>
    <p className="muted">{release ? <>Стабильный релиз <a href={release.url}>{release.version}</a></>
      : <>Список установщиков временно недоступен. Проверьте <a href={officialReleases}>официальные релизы на GitHub</a>.</>}</p>
    <div className="download-grid">
      {platforms.map(({ id, title, requirements, action }) => {
        const asset = release?.[id];
        return <section className="download-card" key={id}>
          <h2>{title}</h2>
          <p>{requirements}</p>
          {asset ? <>
            <a className="primary" href={asset.url}>{action}</a>
            {asset.size && <p className="muted">{new Intl.NumberFormat('ru-RU', { maximumFractionDigits: 1 }).format(asset.size / 1024 ** 2)} МиБ</p>}
            {asset.sha256 && <details><summary>Контрольная сумма SHA-256</summary><code>{asset.sha256}</code></details>}
          </> : release && <p className="muted">Установщик для этой системы пока не опубликован.</p>}
        </section>;
      })}
    </div>
    <div className="actions site-info-links">
      {release?.checksums && <a href={release.checksums.url}>Файл checksums.sha256</a>}
      <Link href="/support">Инструкция и FAQ</Link>
      <a href={officialReleases}>Все релизы</a>
    </div>
  </section>;
}
