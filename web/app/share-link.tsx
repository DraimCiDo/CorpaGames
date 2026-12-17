'use client';

import { useState } from 'react';

export default function ShareLink({ url }: { url: string }) {
  const [message, setMessage] = useState('');
  return <div className="share">
    <label>Ссылка на профиль<input readOnly value={url} onFocus={(event) => event.target.select()} /></label>
    <button className="secondary" type="button" onClick={async () => {
      try {
        await navigator.clipboard.writeText(new URL(url, window.location.origin).href);
        setMessage('Ссылка скопирована');
      } catch {
        setMessage('Выделите ссылку в поле и скопируйте её вручную.');
      }
    }}>Копировать</button>
    <span className="share-status" role="status">{message}</span>
  </div>;
}
