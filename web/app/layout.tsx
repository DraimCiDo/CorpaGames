import type { Metadata } from 'next';
import Link from 'next/link';
import type { ReactNode } from 'react';
import './styles.css';

export const metadata: Metadata = {
  title: { default: 'CorpaGames', template: '%s | CorpaGames' },
  description: 'Лаунчер CorpaGames, загрузки, аккаунты и общие показатели',
  icons: { icon: '/corpagames.png' },
};

export default function RootLayout({ children }: { children: ReactNode }) {
  return <html lang="ru">
    <body>
      <header className="bar"><nav className="wrap" aria-label="Главная навигация">
        <Link className="brand" href="/"><img src="/corpagames.png" alt="" width="36" height="36" />CorpaGames</Link>
        <div className="nav-actions">
          <Link className="nav-link" href="/download">Скачать</Link>
          <Link className="nav-link" href="/support">Поддержка</Link>
          <a className="nav-link" href="/status">Статус</a>
          <Link className="nav-link" href="/account">Аккаунт</Link>
        </div>
      </nav></header>
      <main className="wrap main">{children}</main>
      <footer className="wrap site-footer"><Link href="/privacy">Приватность</Link></footer>
    </body>
  </html>;
}
