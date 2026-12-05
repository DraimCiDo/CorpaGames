import Link from 'next/link';
import { login, register } from './actions';

const errors: Record<string, string> = {
  input: 'Проверьте почту и пароль. Пароль должен содержать от 12 до 128 символов.',
  credentials: 'Почта или пароль неверны.',
  registration: 'Не удалось зарегистрировать эту почту.',
  limit: 'Слишком много попыток. Попробуйте чуть позже.',
  service: 'Сервер аккаунтов временно недоступен. Попробуйте позже.',
};

export default function AuthForm({ registration, error, passwordReset, deleted }: { registration: boolean; error?: string; passwordReset?: boolean; deleted?: boolean }) {
  return <section className="surface auth" aria-labelledby="auth-title">
    <h1 id="auth-title">{registration ? 'Создать аккаунт' : 'Вход в CorpaGames'}</h1>
    <p className="muted">{registration ? 'Один аккаунт для сайта и лаунчера. Новый профиль открыт, видимость можно изменить.' : 'Используйте ту же почту и пароль, что и в лаунчере.'}</p>
    {error && Object.hasOwn(errors, error) && <p className="feedback error" role="alert">{errors[error]}</p>}
    {deleted && <p className="feedback" role="status">Аккаунт удалён. Локальные установки игр сохранены.</p>}
    {passwordReset && <p className="feedback" role="status">Пароль изменён. Войдите с новым паролем.</p>}
    <form action={registration ? register : login}>
      {registration && <label>Имя в профиле<input name="displayName" autoComplete="nickname" maxLength={64} /></label>}
      <label>Электронная почта<input type="email" name="email" autoComplete="username" maxLength={254} required /></label>
      <label>Пароль<input type="password" name="password" autoComplete={registration ? 'new-password' : 'current-password'} minLength={12} maxLength={128} required /></label>
      <button className="primary" type="submit">{registration ? 'Зарегистрироваться' : 'Войти'}</button>
    </form>
    {!registration && <p><Link href="/recover">Забыли пароль?</Link></p>}
    <p className="alternate">{registration ? 'Уже есть аккаунт?' : 'Ещё нет аккаунта?'}{' '}
      <Link href={registration ? '/login' : '/register'}>{registration ? 'Войти' : 'Создать аккаунт'}</Link>
    </p>
  </section>;
}
