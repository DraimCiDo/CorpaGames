import { readFile } from 'node:fs/promises';
import { linkVerifiedWalletAccount, recordVerifiedUnlock, registerWalletAchievement, reverseWalletAward } from './achievement-wallet.js';
import { createPool } from './database.js';

const uuid = /^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/i;
const providerName = /^[a-z][a-z0-9_-]{0,31}$/;
const timestamp = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}(?:\.\d{1,6})?Z$/;

function object(value: unknown): Record<string, unknown> {
  if (!value || typeof value !== 'object' || Array.isArray(value)) throw new Error('Expected a JSON object');
  return value as Record<string, unknown>;
}

function field(data: Record<string, unknown>, key: string, limit: number, pattern?: RegExp) {
  const value = data[key];
  if (typeof value !== 'string' || value.length > limit || value.trim() !== value
      || !value || /\p{Cc}/u.test(value) || (pattern && !pattern.test(value)))
    throw new Error('Invalid wallet input');
  return value;
}

function reference(data: Record<string, unknown>) {
  return {
    provider: field(data, 'provider', 32, providerName),
    externalGameId: field(data, 'externalGameId', 200),
    externalAchievementId: field(data, 'externalAchievementId', 250),
  };
}

async function execute(command: string, data: Record<string, unknown>) {
  const pool = createPool(process.env.DATABASE_URL);
  try {
    if (command === 'map') {
      if (!Array.isArray(data.references) || data.references.length < 1 || data.references.length > 50)
        throw new Error('Expected verified references');
      await registerWalletAchievement(pool, {
        id: field(data, 'id', 36, uuid).toLowerCase(),
        gameId: field(data, 'gameId', 36, uuid).toLowerCase(),
        title: field(data, 'title', 250),
        references: data.references.map(value => reference(object(value))),
      });
      return { status: 'mapped' };
    }
    if (command === 'link') {
      const linked = await linkVerifiedWalletAccount(pool, field(data, 'profileId', 36, uuid),
        field(data, 'provider', 32, providerName), field(data, 'subject', 255));
      return { status: linked ? 'linked' : 'ineligible' };
    }
    if (command === 'award') {
      const unlockedAt = field(data, 'unlockedAt', 27, timestamp);
      if (!Number.isFinite(Date.parse(unlockedAt)) || typeof data.rarityPercent !== 'number')
        throw new Error('Invalid verified unlock');
      return recordVerifiedUnlock(pool, {
        ...reference(data),
        subject: field(data, 'subject', 255),
        evidenceId: field(data, 'evidenceId', 250),
        unlockedAt,
        rarityPercent: data.rarityPercent,
      });
    }
    const awardId = field(data, 'awardId', 19, /^[1-9][0-9]*$/);
    if (BigInt(awardId) > 9223372036854775807n) throw new Error('Invalid award ID');
    const entryId = await reverseWalletAward(pool, awardId,
      field(data, 'operator', 100), field(data, 'reason', 500));
    return entryId ? { status: 'reversed', entryId } : { status: 'ineligible' };
  } finally {
    await pool.end();
  }
}

const [command, path, ...extra] = process.argv.slice(2);
if (!path || extra.length || !['map', 'link', 'award', 'reverse'].includes(command)) {
  console.error('Usage: npm run wallet:manage -- <map|link|award|reverse> <trusted-input.json>');
  process.exitCode = 2;
} else {
  try {
    const result = await execute(command, object(JSON.parse(await readFile(path, 'utf8'))));
    console.log(JSON.stringify(result));
    if (result.status === 'ineligible') process.exitCode = 1;
  } catch {
    console.error('Wallet operation failed. Verify the trusted input and database configuration.');
    process.exitCode = 1;
  }
}
