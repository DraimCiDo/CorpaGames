export function formatPlayDuration(milliseconds: number) {
  const minutes = Math.floor(milliseconds / 60_000);
  if (minutes === 0 && milliseconds > 0) return 'Меньше минуты';
  const hours = Math.floor(minutes / 60);
  return hours ? `${hours} ч ${minutes % 60} мин` : `${minutes} мин`;
}
