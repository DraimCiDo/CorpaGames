import Link from 'next/link';
import PlatformMetrics from './platform-metrics';
import { sessionToken } from './platform';

export default async function HomePage() {
  const signedIn = await sessionToken();
  return <><section className="surface intro">
    <img src="/corpagames.png" alt="" width="74" height="74" />
    <h1>CorpaGames</h1>
    <p className="muted">Скачайте лаунчер и войдите в свой аккаунт, чтобы синхронизировать друзей и игровое время.</p>
    <div className="actions">
      <Link className="primary" href="/download">Скачать лаунчер</Link>
      {signedIn ? <Link className="secondary" href="/account">Открыть аккаунт</Link> : <>
        <Link className="secondary" href="/register">Создать аккаунт</Link>
        <Link className="secondary" href="/login">Войти</Link>
      </>}
    </div>
  </section><PlatformMetrics /></>;
}
