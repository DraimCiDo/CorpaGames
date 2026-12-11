import { buildApp } from './app.js';
import { resolveCatalogGame, resolveCatalogGameById } from './catalog.js';
import { configuredRetentionPolicy } from './account-retention.js';
import { configuredAccountEmail } from './account-email.js';
import { checkDatabase, createPool } from './database.js';
import { createDownloadAuthorizer } from './download-event-auth.js';
import { configuredOidcAuthenticator } from './oidc.js';
import { createNativeAuthenticator } from './native-auth.js';
import { recordDownloadCompletions } from './download-events.js';
import { configuredSteamAchievementCatalog } from './steam-achievements.js';
import { createSteamRarityLookup } from './steam-rarity.js';
import { configuredSaveStorage } from './cloud-save-storage.js';
import { configuredSaveProfileCatalog } from './cloud-save-profiles.js';

function readPort(value: string | undefined) {
  const port = Number(value ?? '3000');
  if (!Number.isInteger(port) || port < 1 || port > 65_535) {
    throw new Error('PORT must be an integer between 1 and 65535');
  }
  return port;
}

const env = { host: process.env.HOST ?? '127.0.0.1', port: readPort(process.env.PORT) };
const trustProxy = process.env.TRUST_PROXY_HOPS ?? '0';
if (trustProxy !== '0' && trustProxy !== '1') {
  throw new Error('TRUST_PROXY_HOPS must be 0 or 1');
}
const pool = createPool(process.env.DATABASE_URL);
const authenticate = createNativeAuthenticator(pool, configuredOidcAuthenticator(process.env));
const app = await buildApp({
  trustProxy: trustProxy === '1' ? (_address, hop) => hop === 0 : false,
  logger: { redact: ['req.headers.authorization', 'req.headers.cookie'] },
  checkDatabase: () => checkDatabase(pool),
  resolveGame: (reference) => resolveCatalogGame(pool, reference),
  resolveGameById: (gameId) => resolveCatalogGameById(pool, gameId),
  nativeAuthPool: pool,
  retentionPolicy: configuredRetentionPolicy(process.env),
  sendAccountEmail: configuredAccountEmail(process.env),
  accounts: { pool, authenticate },
  steamAchievements: configuredSteamAchievementCatalog(process.env),
  steamRarity: createSteamRarityLookup(),
  saveStorage: configuredSaveStorage(process.env),
  saveProfiles: configuredSaveProfileCatalog(process.env),
  downloads: {
    authorize: createDownloadAuthorizer(authenticate),
    record: (events) => recordDownloadCompletions(pool, events),
  },
});

pool.on('error', () => app.log.error('Idle database connection failed'));
app.addHook('onClose', async () => { await pool.end(); });

async function shutdown() {
  try {
    await app.close();
  } catch {
    app.log.error('API shutdown failed');
    process.exitCode = 1;
  }
}

process.once('SIGINT', shutdown);
process.once('SIGTERM', shutdown);

try {
  await app.listen(env);
} catch (error) {
  app.log.error(error, 'API startup failed');
  await shutdown();
  process.exitCode = 1;
}
