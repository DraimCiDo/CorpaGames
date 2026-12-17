import { confirmAccountEmail, deleteAccount, requestEmailConfirmation, revokeAccountDevice, unlinkAccountProvider } from '../actions';
import { platform, profileIdPattern, providerPattern, sessionToken } from '../platform';

type Device = { id: string; deviceName: string; createdAt: string; lastUsedAt: string; expiresAt: string; current: boolean };
type Provider = { provider: string; subject: string; linkedAt: string };
const notices: Record<string, string> = {
  'email-sent': 'Письмо с кодом подтверждения запрошено. Проверьте входящие и папку «Спам».',
  verified: 'Электронная почта подтверждена.',
  'provider-disconnected': 'Игровой аккаунт отвязан. Уже заработанные очки сохранены.',
  'devices-updated': 'Список устройств обновлён.',
  code: 'Код неверен, уже использован или срок его действия истёк.',
  input: 'Проверьте введённые данные.',
  limit: 'Слишком много запросов. Подождите перед следующей попыткой.',
  service: 'Сервис временно недоступен. Проверьте состояние аккаунта перед повтором запроса.',
  password: 'Пароль неверен. Аккаунт сохранён.',
  identity: 'Не удалось подтвердить аккаунт. Используйте его пароль CorpaGames.',
};
export default async function AccountSecurity({ notice, profileId }: { notice?: string; profileId: string }) {
  const token = await sessionToken();
  if (!token) return null;
  const headers = { authorization: `Bearer ${token}` };
  const [email, devices, providers] = await Promise.all([platform('/v1/auth/email', { headers }),
    platform('/v1/auth/sessions', { headers }), platform('/v1/me/providers', { headers })]);
  const emailData = email.ok ? await email.json().catch(() => null) as { emailVerified?: boolean; deliveryConfigured?: boolean } | null : null;
  const data = devices.ok ? await devices.json().catch(() => null) as { sessions?: Device[] } | null : null;
  const sessions = Array.isArray(data?.sessions) ? data.sessions.filter(device => typeof device.id === 'string'
    && profileIdPattern.test(device.id) && typeof device.deviceName === 'string' && typeof device.current === 'boolean') : [];
  const providerData = providers.ok ? await providers.json().catch(() => null) as { providers?: Provider[] } | null : null;
  const bindings = Array.isArray(providerData?.providers) ? providerData.providers.filter(link => link
    && typeof link.provider === 'string' && providerPattern.test(link.provider)
    && typeof link.subject === 'string' && link.subject.length > 0 && link.subject.length <= 255) : [];
  return <section className="account-play-time" aria-labelledby="security-title">
    <h2 id="security-title">Безопасность аккаунта</h2>
    {notice && Object.hasOwn(notices, notice) && <p className="feedback" role="status">{notices[notice]}</p>}
    <h3>Электронная почта</h3>
    {emailData ? emailData.emailVerified ? <p>Почта подтверждена.</p> : <>
      <p className="muted">Подтвердите адрес кодом из письма. Код действует 30 минут.</p>
      {!emailData.deliveryConfigured && <p>Отправка писем пока недоступна.</p>}
      <form action={requestEmailConfirmation}><button className="secondary" type="submit" disabled={!emailData.deliveryConfigured}>Получить код подтверждения</button></form>
      <form action={confirmAccountEmail}>
        <label>Код из письма<input name="code" autoComplete="one-time-code" minLength={46} maxLength={46} required /></label>
        <button className="secondary" type="submit">Подтвердить почту</button>
      </form>
    </> : <p>Не удалось загрузить статус почты.</p>}
    <h3>Устройства</h3>
    {devices.ok ? <>
      <ul>{sessions.map(device => <li key={device.id}>
        <strong>{device.deviceName}{device.current ? ' (это устройство)' : ''}</strong>
        <p className="muted">Последняя активность <time dateTime={device.lastUsedAt}>{device.lastUsedAt}</time></p>
        <form action={revokeAccountDevice}><input type="hidden" name="sessionId" value={device.id} /><button className="secondary" type="submit">Выйти с устройства</button></form>
      </li>)}</ul>
      <form action={revokeAccountDevice}><button className="secondary" type="submit">Выйти со всех остальных устройств</button></form>
    </> : <p>Не удалось загрузить список устройств.</p>}
    <h3>Подтверждённые игровые аккаунты</h3>
    <p className="muted">Отвязка прекращает новые начисления от провайдера. Уже заработанные очки и локальные достижения сохраняются.</p>
    {!providers.ok ? <p>Не удалось загрузить привязки.</p> : bindings.length === 0 ? <p>Подтверждённых привязок нет.</p> :
      <ul>{bindings.map(link => <li key={JSON.stringify([link.provider, link.subject])}>
        <strong>{link.provider} · {link.subject}</strong>
        <details>
          <summary>Отвязать игровой аккаунт</summary>
          <form action={unlinkAccountProvider}>
            <input type="hidden" name="profileId" value={profileId} />
            <input type="hidden" name="provider" value={link.provider} />
            <input type="hidden" name="subject" value={link.subject} />
            <label>Пароль CorpaGames<input type="password" name="password" autoComplete="current-password" minLength={12} maxLength={128} required /></label>
            <label>Введите UNLINK для подтверждения<input name="confirmation" pattern="UNLINK" maxLength={6} required autoComplete="off" /></label>
            <button className="secondary" type="submit">Подтвердить отвязку</button>
          </form>
        </details>
      </li>)}</ul>}
    <h3>Данные аккаунта</h3>
    <p className="muted">Экспорт включает профиль, игровые часы, доступную переписку и метаданные облачных сохранений. Файлы игровых сохранений можно скачать отдельно в лаунчере.</p>
    <p><a href="/account/export" download>Скачать экспорт аккаунта (.jsonl)</a></p>
    <details>
      <summary>Удалить аккаунт</summary>
      <p>Профиль {profileId}, его сообщения, достижения и облачные сохранения будут удалены. Все устройства выйдут из аккаунта. Локальные установки игр сохранятся. Если нужна копия данных, сначала скачайте экспорт.</p>
      <form action={deleteAccount}>
        <input type="hidden" name="profileId" value={profileId} />
        <label>Пароль CorpaGames<input type="password" name="password" autoComplete="current-password" minLength={12} maxLength={128} required /></label>
        <label>Введите DELETE для подтверждения<input name="confirmation" pattern="DELETE" maxLength={6} required autoComplete="off" /></label>
        <button className="secondary" type="submit">Удалить аккаунт навсегда</button>
      </form>
    </details>
  </section>;
}
