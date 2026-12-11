import Link from 'next/link';

export default function NotFound() {
  return <section className="surface"><h1>Страница недоступна</h1><p className="muted">Проверьте адрес. Владелец мог закрыть профиль.</p><Link href="/">На главную</Link></section>;
}
