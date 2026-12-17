import Link from 'next/link';
import { changeRecoveredPassword, requestPasswordRecovery } from '../actions';

export const metadata = { title: 'Восстановление аккаунта', robots: { index: false, follow: false } };
const errors: Record<string, string> = {
  input: 'Проверьте почту, код и новый пароль. Пароль должен содержать от 12 до 128 символов.',
  code: 'Код неверен, уже использован или срок его действия истёк. Запросите новый код.',
  limit: 'Слишком много запросов. Подождите перед следующей попыткой.',
  service: 'Отправка писем временно недоступна. Попробуйте позже.',
};
export default async function RecoverPage({ searchParams }: { searchParams: Promise<{ error?: string; sent?: string }> }) {
  const { error, sent } = await searchParams;
  return <section className="surface auth">
    <h1>Восстановление аккаунта</h1>
    <p className="muted">Запросите письмо, затем вставьте код и задайте новый пароль. Код действует 15 минут. После смены пароля все устройства выйдут из аккаунта.</p>
    {sent === '1' && <p className="feedback" role="status">Если для этой почты доступно восстановление, письмо с кодом отправлено. Проверьте также папку «Спам».</p>}
    {error && Object.hasOwn(errors, error) && <p className="feedback error" role="alert">{errors[error]}</p>}
    <form action={requestPasswordRecovery}>
      <label>Электронная почта<input type="email" name="email" autoComplete="username" maxLength={254} required /></label>
      <button className="secondary" type="submit">Получить код</button>
    </form>
    <form action={changeRecoveredPassword}>
      <label>Код из письма<input name="code" autoComplete="one-time-code" minLength={46} maxLength={46} required /></label>
      <label>Новый пароль<input type="password" name="password" autoComplete="new-password" minLength={12} maxLength={128} required /></label>
      <button className="primary" type="submit">Изменить пароль</button>
    </form>
    <p><Link href="/login">Вернуться ко входу</Link></p>
  </section>;
}
