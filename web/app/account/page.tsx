import Link from 'next/link';
import { redirect } from 'next/navigation';
import { logout, setDisplayName, setVisibility } from '../actions';
import { publicProfilePath, publicProfileUrl, readAccount } from '../platform';
import ShareLink from '../share-link';
import ProfileAppearance from './profile-appearance';
import AccountPlayTime from './play-time';
import ActivityVisibility from './activity-visibility';
import AchievementWallet from './achievement-wallet';
import AccountSecurity from './security';

export const metadata = { title: 'Аккаунт', robots: { index: false, follow: false } };

export default async function AccountPage({ searchParams }: {
  searchParams: Promise<{ error?: string; saved?: string; security?: string; walletBefore?: string | string[] }>;
}) {
  const account = await readAccount();
  if (account.status === 401 || account.status === 404) redirect('/login');
  if (!account.profile) return <section className="surface"><h1>Аккаунт</h1><p role="alert">Сервер аккаунтов временно недоступен.</p></section>;
  const profile = account.profile;
  const { error, saved, walletBefore, security } = await searchParams;
  const visibilityDescription = {
    public: 'Профиль доступен всем по ссылке.',
    friends: 'Профиль доступен вам и друзьям, которые вошли в аккаунт.',
    private: 'Страница профиля скрыта.',
  };
  return <section className="surface account">
    <h1>{profile.displayName || 'Ваш профиль'}</h1>
    <p className="muted">{visibilityDescription[profile.visibility]}</p>
    {profile.visibility !== 'private' && <>
      <ShareLink url={publicProfileUrl(profile.profileId)} />
      <Link href={publicProfilePath(profile.profileId)}>Открыть профиль</Link>
    </>}
    {error === 'visibility' && <p className="feedback error" role="alert">Не удалось изменить видимость.</p>}
    {saved === '1' && <p className="feedback" role="status">Видимость обновлена.</p>}
    <div className="actions account-actions">
      <form action={setVisibility}>
        <label>Видимость профиля{' '}
          <select name="visibility" defaultValue={profile.visibility}>
            <option value="public">Для всех</option>
            <option value="friends">Для друзей</option>
            <option value="private">Скрыт</option>
          </select>
        </label>
        <button className="secondary" type="submit">Сохранить</button>
      </form>
      <form action={logout}><button className="secondary" type="submit">Выйти</button></form>
    </div>
    <form action={setDisplayName} className="account-actions">
      <label>Ник профиля{' '}
        <input name="displayName" defaultValue={profile.displayName || ''} minLength={1} maxLength={128} required />
      </label>
      <button className="secondary" type="submit">Сохранить ник</button>
    </form>
    {error === 'nickname' && <p className="feedback error" role="alert">Не удалось изменить ник. Введите от 1 до 64 символов без управляющих знаков.</p>}
    {saved === 'nickname' && <p className="feedback" role="status">Ник обновлён. ID и ссылка профиля сохранены.</p>}
    <ProfileAppearance saved={saved === 'appearance'} failed={error === 'appearance'} />
    <AccountPlayTime />
    <AchievementWallet before={walletBefore} />
    <ActivityVisibility saved={saved === 'activity'} failed={error === 'activity'} />
    <AccountSecurity notice={security} profileId={profile.profileId} />
  </section>;
}
