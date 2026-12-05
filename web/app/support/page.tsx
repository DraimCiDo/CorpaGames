import Link from 'next/link';

export const metadata = { title: 'Поддержка' };
const repository = 'https://github.com/DraimCiDo/CorpaGames';

export default function SupportPage() {
  return <section className="surface site-info">
    <h1>Поддержка CorpaGames</h1>
    <div className="actions site-info-links">
      <Link className="secondary" href="/download">Скачать лаунчер</Link>
      <a className="secondary" href={repository + '/issues'}>Сообщить о проблеме на GitHub</a>
    </div>
    <h2>Как установить лаунчер?</h2>
    <p>В Windows запустите Setup. В Linux дайте AppImage право на выполнение и откройте файл. Если система не поддерживает FUSE,
      попробуйте запустить AppImage с аргументом <code>--appimage-extract-and-run</code>.</p>
    <p><a href={repository + '/blob/main/docs/LINUX_APPIMAGE.md'}>Инструкция по Linux и Steam Deck</a></p>
    <h2>Как проверить установщик?</h2>
    <p>Сравните SHA-256 скачанного файла с суммой на странице загрузки или в файле <code>checksums.sha256</code> из того же релиза.</p>
    <div className="command-list">
      <code>Get-FileHash .\имя-файла.exe -Algorithm SHA256</code>
      <code>sha256sum имя-файла.AppImage</code>
    </div>
    <h2>Зачем нужен аккаунт?</h2>
    <p>Один аккаунт работает на сайте и в лаунчере. После входа синхронизируются профиль, друзья, чат и учтённое игровое время.
      Видимость профиля можно менять в <Link href="/account">личном кабинете</Link>.</p>
  </section>;
}
