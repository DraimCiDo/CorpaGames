import { notFound } from 'next/navigation';
import type { Metadata } from 'next';
import ShareLink from '../../share-link';
import { formatPlayDuration } from '../../play-time-format';
import ActivityRefresh from './activity-refresh';
import { platform, profileIdPattern, publicProfileUrl, sessionToken } from '../../platform';
import type { PublicProfile } from '../../platform';

type Params = { params: Promise<{ profileId: string }> };

export async function generateMetadata({ params }: Params): Promise<Metadata> {
  const { profileId } = await params;
  return { title: 'Профиль', alternates: profileIdPattern.test(profileId) ? { canonical: publicProfileUrl(profileId) } : undefined };
}

export default async function ProfilePage({ params }: Params) {
  const { profileId } = await params;
  if (!profileIdPattern.test(profileId)) notFound();
  const token = await sessionToken();
  const response = await platform(`/v1/profiles/${profileId}`, token ? { headers: { authorization: `Bearer ${token}` } } : undefined);
  if (response.status === 404) notFound();
  if (!response.ok) return <section className="surface"><h1>Профиль</h1><p role="alert">Сервер профилей временно недоступен.</p></section>;
  const profile = await response.json() as PublicProfile;
  const game = profile.activity?.game;
  const gameUrl = game && profileIdPattern.test(game.id) ? `arachnel://game/${game.id.toLowerCase()}` : null;
  return <section className="surface account">
    <h1>{profile.displayName || 'Профиль игрока'}</h1>
    {profile.activity && <>
      <p className="profile-activity">
        {game ? <>Сейчас играет <strong>{gameUrl ? <a href={gameUrl}>{game.title}</a> : game.title}</strong></>
          : profile.activity.online ? 'В сети' : 'Не в сети'}
      </p>
      <ActivityRefresh />
    </>}
    {typeof profile.playTimeMilliseconds === 'number' && <section className="account-play-time" aria-labelledby="public-play-time">
      <h2 id="public-play-time">Игровое время</h2>
      <p>{formatPlayDuration(profile.playTimeMilliseconds)}</p>
    </section>}
    {profile.games && <section className="account-play-time" aria-labelledby="recent-games">
      <h2 id="recent-games">Недавние игры</h2>
      {profile.games.length === 0 ? <p>Пока нет учтённых игр.</p> : <ul>
        {profile.games.map(game => <li key={game.gameId}>
          <a href={`arachnel://game/${game.gameId}`}>{game.title}</a>{' — '}
          {formatPlayDuration(game.milliseconds)}{' · '}
          <time dateTime={new Date(game.lastPlayedAtMs).toISOString()}>
            {new Date(game.lastPlayedAtMs).toLocaleDateString('ru-RU', { timeZone: 'UTC' })}
          </time>
        </li>)}
      </ul>}
    </section>}
    <ShareLink url={publicProfileUrl(profile.profileId)} />
  </section>;
}
