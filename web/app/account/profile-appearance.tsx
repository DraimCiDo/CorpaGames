import { platform, sessionToken } from '../platform';
import { saveProfileAppearance } from '../actions';
import { genres, themes } from '../profile-options';
import type { Customization } from '../profile-options';

export default async function ProfileAppearance({ saved, failed }: { saved: boolean; failed: boolean }) {
  const token = await sessionToken();
  const response = await platform('/v1/me/profile-customization', { headers: { authorization: `Bearer ${token}` } });
  if (!response.ok) return <p role="alert">Не удалось загрузить оформление профиля.</p>;
  const style = await response.json() as Customization;
  return <section className="profile-editor" aria-labelledby="appearance-heading">
    <h2 id="appearance-heading">Оформление профиля</h2>
    {saved && <p role="status">Профиль обновлён.</p>}
    {failed && <p role="alert">Не удалось сохранить профиль. Проверьте поля и изображения.</p>}
    <form action={saveProfileAppearance}>
      <label>О себе<textarea name="summary" maxLength={500} defaultValue={style.summary} rows={4} /></label>
      <label>Тема<select name="theme" defaultValue={style.theme}>
        {Object.entries(themes).map(([id, label]) => <option key={id} value={id}>{label}</option>)}
      </select></label>
      <fieldset><legend>Любимые жанры · до шести</legend><div className="genre-options">
        {Object.entries(genres).map(([id, label]) => <label key={id}>
          <input type="checkbox" name="favoriteGenres" value={id} defaultChecked={style.favoriteGenres.includes(id)} />{label}
        </label>)}
      </div></fieldset>
      <label>Аватар · PNG, JPEG или WebP, до 2 МиБ
        <input type="file" name="avatarUpload" accept="image/png,image/jpeg,image/webp" />
      </label>
      {style.avatar && <><img className="profile-avatar" src={style.avatar} alt="Текущий аватар" />
        <label><input type="checkbox" name="removeAvatar" />Удалить аватар</label></>}
      <label>Обложка · PNG, JPEG или WebP, до 2 МиБ
        <input type="file" name="coverUpload" accept="image/png,image/jpeg,image/webp" />
      </label>
      {style.cover && <><img className="profile-cover-preview" src={style.cover} alt="Текущая обложка" />
        <label><input type="checkbox" name="removeCover" />Удалить обложку</label></>}
      <label><input type="checkbox" name="showFriends" defaultChecked={style.showFriends} />Показывать число друзей и открытые профили друзей</label>
      <p className="muted">Описание, изображения и любимые жанры доступны тем, кто может видеть ваш профиль. Настройки часов и активности действуют отдельно.</p>
      <button type="submit">Сохранить оформление</button>
    </form>
  </section>;
}
