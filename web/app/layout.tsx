import type { Metadata } from 'next';
import Link from 'next/link';
import type { ReactNode } from 'react';
import './styles.css';

export const metadata: Metadata = {
  title: { default: 'CorpaGames', template: '%s | CorpaGames' },
  description: 'Аккаунты и публичные профили CorpaGames',
  icons: { icon: '/corpagames.png' },
};

export default function RootLayout({ children }: { children: ReactNode }) {
  return <html lang="ru">
    <body>
      <header className="bar"><nav className="wrap" aria-label="Главная навигация">
        <Link className="brand" href="/"><img src="/corpagames.png" alt="" width="36" height="36" />CorpaGames</Link>
        <div className="nav-actions">
          <a className="nav-link" href="/status">Статус</a>
          <Link className="nav-link" href="/account">Аккаунт</Link>
        </div>
      </nav></header>
      <main className="wrap main">{children}</main>
    </body>
  </html>;
}
