import { notFound } from 'next/navigation';
import type { Metadata } from 'next';
import Link from 'next/link';
import ShareLink from '../../share-link';
import { formatPlayDuration } from '../../play-time-format';
import ActivityRefresh from './activity-refresh';
import { platform, profileIdPattern, publicProfileUrl, sessionToken } from '../../platform';
import type { PublicProfile } from '../../platform';
import { defaultCustomization, genres } from '../../profile-options';
import { changeProfileFriend } from '../../actions';

type Params = { params: Promise<{ profileId: string }>; searchParams?: Promise<{ error?: string }> };

export async function generateMetadata({ params }: Params): Promise<Metadata> {
  const { profileId } = await params;
  return { title: 'Профиль', alternates: profileIdPattern.test(profileId) ? { canonical: publicProfileUrl(profileId) } : undefined };
}

export default async function ProfilePage({ params, searchParams }: Params) {
  const { profileId } = await params;
  if (!profileIdPattern.test(profileId)) notFound();
  const error = (await searchParams)?.error;
  const token = await sessionToken();
  const response = await platform(`/v1/profiles/${profileId}`, token ? { headers: { authorization: `Bearer ${token}` } } : undefined);
  if (response.status === 404) notFound();
  if (!response.ok) return <section className="surface"><h1>Профиль</h1><p role="alert">Сервер профилей временно недоступен.</p></section>;
  const profile = await response.json() as PublicProfile;
  const style = profile.customization ?? defaultCustomization;
  const game = profile.activity?.game;
  const relation = profile.relationship;
  return <article className={`player-profile theme-${style.theme}`}>
    <ActivityRefresh />
    <div className="profile-cover">{style.cover && <img src={style.cover} alt="" />}</div>
    <header className="profile-heading">
      {style.avatar ? <img className="profile-avatar" src={style.avatar} alt={`Аватар ${profile.displayName || 'игрока'}`} />
        : <div className="profile-avatar avatar-fallback" aria-hidden="true">{(profile.displayName || '?').slice(0, 1)}</div>}
      <div className="profile-identity"><p className="profile-eyebrow">CORPAGAMES COMMUNITY</p>
        <h1>{profile.displayName || 'Профиль игрока'}</h1>
        {profile.activity && <p className="profile-activity">
          {game ? <>Сейчас играет <a href={`arachnel://game/${game.id}`}>{game.title}</a></>
            : profile.activity.online ? 'В сети' : 'Не в сети'}
        </p>}
        <p className="muted">В сообществе с {new Date(profile.memberSince).toLocaleDateString('ru-RU', { timeZone: 'UTC' })}</p>
      </div>
      <div className="profile-actions">
        {relation?.relation === 'self' && <Link className="button secondary" href="/account">Редактировать профиль</Link>}
        {relation && relation.relation !== 'self' && <form action={changeProfileFriend}>
          <input type="hidden" name="profileId" value={profile.profileId} />
          <input type="hidden" name="relationshipId" value={relation.relationshipId || ''} />
          <input type="hidden" name="action" value={relation.relation === 'none' ? 'request' : relation.relation === 'incoming' ? 'accept' : 'remove'} />
          <button type="submit" className="secondary">{relation.relation === 'none' ? 'Добавить в друзья' : relation.relation === 'incoming'
            ? 'Принять заявку' : relation.relation === 'outgoing' ? 'Отменить заявку' : 'Удалить из друзей'}</button>
        </form>}
        {!token && <Link href="/login">Войти, чтобы добавить в друзья</Link>}
      </div>
    </header>
    {error === 'friend' && <p className="feedback error" role="alert">Не удалось изменить заявку. Обновите профиль и повторите попытку.</p>}
    <div className="profile-columns"><div className="profile-main">
      <section className="profile-panel"><h2>Об игроке</h2>
        <p className="profile-summary">{style.summary || 'Игрок пока не рассказал о себе.'}</p>
        {style.favoriteGenres.length > 0 && <><h3>Любимые жанры</h3><div className="profile-tags">
          {style.favoriteGenres.map(id => <span key={id}>{genres[id] || id}</span>)}
        </div></>}
      </section>
      <section className="profile-panel"><h2>Недавние игры</h2>
        {!profile.games ? <p className="muted">История игр скрыта владельцем.</p>
          : profile.games.length === 0 ? <p>Пока нет учтённых игр.</p> : <div className="profile-games">
            {profile.games.map(game => <article className="profile-game" key={game.gameId}>
              <div className="game-monogram" aria-hidden="true">{game.title.slice(0, 2)}</div>
              <div><h3><a href={`arachnel://game/${game.gameId}`}>{game.title}</a></h3>
                <p>{formatPlayDuration(game.milliseconds)} за всё время</p>
                <time dateTime={new Date(game.lastPlayedAtMs).toISOString()}>
                  Последняя игра: {new Date(game.lastPlayedAtMs).toLocaleDateString('ru-RU', { timeZone: 'UTC' })}
                </time>
              </div>
            </article>)}
          </div>}
      </section>
    </div><aside className="profile-aside">
      <section className="profile-panel"><h2>Игровое время</h2>
        <p className="profile-stat">{typeof profile.playTimeMilliseconds === 'number' ? formatPlayDuration(profile.playTimeMilliseconds) : 'Скрыто'}</p>
        <p className="muted">Учтённое время в CorpaGames</p>
      </section>
      {profile.social && <section className="profile-panel"><h2>Друзья <span>{profile.social.friendCount}</span></h2>
        <ul className="profile-friends">{profile.social.friends.map(friend => <li key={friend.profileId}>
          <Link href={`/u/${friend.profileId}`}>{friend.displayName || 'Игрок'}</Link>
        </li>)}</ul>
        {profile.social.friends.length === 0 && <p className="muted">Нет открытых профилей для отображения.</p>}
      </section>}
      <section className="profile-panel profile-share"><h2>Ссылка на профиль</h2><ShareLink url={publicProfileUrl(profile.profileId)} />
        <small className="muted">ID: {profile.profileId}</small>
      </section>
    </aside></div>
  </article>;
}
