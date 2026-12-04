import { setActivityVisibility } from '../actions';
import { platform, sessionToken } from '../platform';

type ActivitySettings = { sharePlayTime: boolean; shareLauncherActivity: boolean };

export default async function ActivityVisibility({ saved, failed }: { saved: boolean; failed: boolean }) {
  const token = await sessionToken();
  if (!token) return null;
  const response = await platform('/v1/me/activity-visibility', { headers: { authorization: `Bearer ${token}` } });
  if (!response.ok) return null;
  const settings = await response.json() as ActivitySettings;
  return <section className="account-play-time activity-settings" aria-labelledby="activity-settings-title">
    <h2 id="activity-settings-title">Данные открытого профиля</h2>
    <p className="muted">Выберите, что увидят посетители вашего профиля.</p>
    {saved && <p className="feedback" role="status">Настройки сохранены.</p>}
    {failed && <p className="feedback error" role="alert">Не удалось сохранить настройки.</p>}
    <form action={setActivityVisibility}>
      <label><input type="checkbox" name="sharePlayTime" defaultChecked={settings.sharePlayTime} /> Показывать общее игровое время</label>
      <label><input type="checkbox" name="shareLauncherActivity" defaultChecked={settings.shareLauncherActivity} /> Показывать статус и текущую игру</label>
      <button className="secondary" type="submit">Сохранить настройки</button>
    </form>
  </section>;
}
