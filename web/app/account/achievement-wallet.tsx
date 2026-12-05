import Link from 'next/link';
import { platform, sessionToken } from '../platform';

type Wallet = {
  balance: string;
  nextBefore: string | null;
  entries: {
    id: string;
    delta: number;
    game: string;
    achievement: string;
    recordedAt: string;
    reversesId: string | null;
  }[];
};

const points = new Intl.NumberFormat('ru-RU');
const change = new Intl.NumberFormat('ru-RU', { signDisplay: 'always' });
const date = new Intl.DateTimeFormat('ru-RU', { dateStyle: 'medium', timeZone: 'UTC' });

export default async function AchievementWallet({ before }: { before?: string | string[] }) {
  const token = await sessionToken();
  if (!token) return null;
  const cursor = typeof before === 'string' && /^[1-9][0-9]{0,18}$/.test(before)
    && BigInt(before) <= 9223372036854775807n ? before : undefined;
  const response = await platform(cursor ? `/v1/me/wallet?before=${cursor}` : '/v1/me/wallet', {
    headers: { authorization: `Bearer ${token}` },
  });
  const wallet = response.ok ? await response.json() as Wallet : null;

  return <section id="achievement-wallet" className="account-play-time" aria-labelledby="achievement-wallet-title">
    <h2 id="achievement-wallet-title">Баллы за подтверждённые достижения</h2>
    {!wallet ? <p role="status">Баланс временно недоступен.</p> : <>
      <p>Баланс <strong>{points.format(BigInt(wallet.balance))}</strong></p>
      {wallet.entries.length === 0 ? <p className="muted">На этой странице пока нет операций.</p> : <ul>
        {wallet.entries.map(entry => <li key={entry.id}>
          <span>
            {entry.reversesId && 'Отмена начисления · '}{entry.achievement} · {entry.game}
            <br /><time className="muted" dateTime={entry.recordedAt}>{date.format(new Date(entry.recordedAt))}</time>
          </span>
          <strong>{change.format(entry.delta)}</strong>
        </li>)}
      </ul>}
      {(cursor || wallet.nextBefore) && <nav className="actions" aria-label="История начислений">
        {cursor && <Link href="/account#achievement-wallet">К новым операциям</Link>}
        {wallet.nextBefore && <Link href={`/account?walletBefore=${wallet.nextBefore}#achievement-wallet`}>Более ранние операции</Link>}
      </nav>}
    </>}
  </section>;
}
