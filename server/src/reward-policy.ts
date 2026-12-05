export const achievementRewardVersion = 1;

export function achievementPoints(percent: number) {
  if (!Number.isFinite(percent) || percent < 0 || percent > 100)
    throw new RangeError('Achievement rarity must be between 0 and 100');
  return Math.max(1, Math.ceil((100 - percent) / 10));
}
