export const genres: Record<string, string> = {
  action: 'Экшен', adventure: 'Приключения', rpg: 'Ролевые игры', strategy: 'Стратегии',
  simulation: 'Симуляторы', sports: 'Спорт', racing: 'Гонки', puzzle: 'Головоломки',
  survival: 'Выживание', horror: 'Ужасы', platformer: 'Платформеры', sandbox: 'Песочницы',
};
export const themes: Record<string, string> = {
  midnight: 'Полночь', emerald: 'Изумруд', violet: 'Аметист', ember: 'Закат',
};
export type Customization = {
  summary: string; theme: string; favoriteGenres: string[]; showFriends: boolean;
  avatar: string | null; cover: string | null;
};
export const defaultCustomization: Customization = {
  summary: '', theme: 'midnight', favoriteGenres: [], showFriends: false, avatar: null, cover: null,
};
