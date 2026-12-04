import { platform, sessionToken } from '../platform';

type PlayTime = {
  totalMilliseconds: number;
  games: { gameId: string; title: string; milliseconds: number }[];
};

function duration(milliseconds: number) {
  const minutes = Math.floor(milliseconds / 60_000);
  if (minutes === 0 && milliseconds > 0) return 'Меньше минуты';
  const hours = Math.floor(minutes / 60);
  return hours ? `${hours} ч ${minutes % 60} мин` : `${minutes} мин`;
}

export default async function AccountPlayTime() {
  const token = await sessionToken();
  if (!token) return null;
  const response = await platform('/v1/me/play-time', { headers: { authorization: `Bearer ${token}` } });
  if (!response.ok) return null;
  const summary = await response.json() as PlayTime;
  const games = summary.games.toSorted((a, b) => b.milliseconds - a.milliseconds);
  return <section className="account-play-time" aria-labelledby="account-play-time">
    <h2 id="account-play-time">Игровое время</h2>
    <p>{duration(summary.totalMilliseconds)}</p>
    {games.length > 0 && <details>
      <summary>По играм</summary>
      <ul>{games.map((game) => <li key={game.gameId}><span>{game.title}</span><strong>{duration(game.milliseconds)}</strong></li>)}</ul>
    </details>}
  </section>;
}
