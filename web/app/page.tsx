import Link from 'next/link';
import { sessionToken } from './platform';

export default async function HomePage() {
  const signedIn = await sessionToken();
  return <section className="surface intro">
    <img src="/corpagames.png" alt="" width="74" height="74" />
    <h1>Ваш аккаунт CorpaGames</h1>
    <p className="muted">Войдите на сайте, чтобы управлять видимостью профиля и делиться ссылкой на него. Тот же аккаунт работает в лаунчере.</p>
    <div className="actions">
      {signedIn ? <Link className="primary" href="/account">Открыть аккаунт</Link> : <>
        <Link className="primary" href="/register">Создать аккаунт</Link>
        <Link className="secondary" href="/login">Войти</Link>
      </>}
    </div>
  </section>;
}
