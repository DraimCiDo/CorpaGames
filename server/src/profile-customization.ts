import sharp from 'sharp';
import type { Pool } from 'pg';
import type { AccountIdentity } from './oidc.js';

export const profileGenres = ['action', 'adventure', 'rpg', 'strategy', 'simulation', 'sports', 'racing', 'puzzle', 'survival', 'horror', 'platformer', 'sandbox'] as const;
export const profileThemes = ['midnight', 'emerald', 'violet', 'ember'] as const;
export type Customization = {
  summary: string; theme: string; favoriteGenres: string[]; showFriends: boolean;
  avatar: string | null; cover: string | null;
};
export type CustomizationDraft = Omit<Customization, 'avatar' | 'cover'> & {
  avatarUpload?: string | null; coverUpload?: string | null;
};
export const customizationFields = `summary, theme, favorite_genres AS "favoriteGenres", show_friends AS "showFriends", avatar, cover`;
export const customizationProperties = {
  summary: { type: 'string', maxLength: 500 }, theme: { type: 'string', enum: profileThemes },
  favoriteGenres: { type: 'array', maxItems: 6, uniqueItems: true, items: { type: 'string', enum: profileGenres } },
  showFriends: { type: 'boolean' },
};
const image = { type: 'string', nullable: true, maxLength: 350000 };
export const customizationSchema = {
  type: 'object', required: ['summary', 'theme', 'favoriteGenres', 'showFriends', 'avatar', 'cover'],
  properties: { ...customizationProperties, avatar: image, cover: image },
};
const empty: Customization = { summary: '', theme: 'midnight', favoriteGenres: [], showFriends: false, avatar: null, cover: null };

export async function readCustomization(pool: Pool, profileId: string): Promise<Customization> {
  const { rows } = await pool.query<Customization>(`SELECT ${customizationFields} FROM profile_customizations WHERE profile_id = $1`, [profileId]);
  return rows[0] ?? { ...empty };
}

export async function normalizeProfileImage(value: string | null | undefined, cover: boolean) {
  if (value === undefined || value === null) return value;
  if (!/^[A-Za-z0-9+/]+={0,2}$/.test(value) || value.length > 2796204) throw new Error('invalid_image');
  const bytes = Buffer.from(value, 'base64');
  if (bytes.length > 2 * 1024 * 1024 || bytes.toString('base64') !== value) throw new Error('invalid_image');
  const png = bytes.subarray(0, 8).equals(Buffer.from('89504e470d0a1a0a', 'hex'));
  const jpeg = bytes[0] === 255 && bytes[1] === 216 && bytes[2] === 255;
  const webp = bytes.toString('ascii', 0, 4) === 'RIFF' && bytes.toString('ascii', 8, 12) === 'WEBP';
  if (!png && !jpeg && !webp) throw new Error('invalid_image');
  const encoded = await sharp(bytes, { limitInputPixels: 12000000, animated: false })
    .rotate().resize(cover ? 1280 : 256, cover ? 320 : 256, { fit: 'cover' })
    .flatten({ background: '#18232f' }).jpeg({ quality: 80, mozjpeg: true }).toBuffer();
  if (encoded.length > 262144) throw new Error('invalid_image');
  return 'data:image/jpeg;base64,' + encoded.toString('base64');
}

export async function saveCustomization(pool: Pool, identity: AccountIdentity, draft: CustomizationDraft,
  avatar: string | null | undefined, cover: string | null | undefined) {
  const { rows } = await pool.query<Customization>(`
    INSERT INTO profile_customizations (profile_id, summary, theme, favorite_genres, show_friends, avatar, cover)
    SELECT profile_id, $3, $4, $5, $6, $7, $8 FROM accounts WHERE issuer = $1 AND subject = $2
    ON CONFLICT (profile_id) DO UPDATE SET summary = EXCLUDED.summary, theme = EXCLUDED.theme,
      favorite_genres = EXCLUDED.favorite_genres, show_friends = EXCLUDED.show_friends,
      avatar = CASE WHEN $9 THEN EXCLUDED.avatar ELSE profile_customizations.avatar END,
      cover = CASE WHEN $10 THEN EXCLUDED.cover ELSE profile_customizations.cover END
    RETURNING ${customizationFields}
  `, [identity.issuer, identity.subject, draft.summary, draft.theme, draft.favoriteGenres, draft.showFriends,
    avatar ?? null, cover ?? null, avatar !== undefined, cover !== undefined]);
  return rows[0] ?? null;
}
