import { platform, sessionToken } from '../platform';
import { formatPlayDuration } from '../play-time-format';

type PlayTime = {
  totalMilliseconds: number;
  games: { gameId: string; title: string; milliseconds: number }[];
};

export default async function AccountPlayTime() {
  const token = await sessionToken();
  if (!token) return null;
  const response = await platform('/v1/me/play-time', { headers: { authorization: `Bearer ${token}` } });
  if (!response.ok) return null;
  const summary = await response.json() as PlayTime;
  const games = summary.games.toSorted((a, b) => b.milliseconds - a.milliseconds);
  return <section className="account-play-time" aria-labelledby="account-play-time">
    <h2 id="account-play-time">Игровое время</h2>
    <p>{formatPlayDuration(summary.totalMilliseconds)}</p>
    {games.length > 0 && <details>
      <summary>По играм</summary>
      <ul>{games.map((game) => <li key={game.gameId}><span>{game.title}</span><strong>{formatPlayDuration(game.milliseconds)}</strong></li>)}</ul>
    </details>}
  </section>;
}
