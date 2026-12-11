import assert from 'node:assert/strict';
import { createHash, randomUUID } from 'node:crypto';
import { test } from 'node:test';
import pg from 'pg';
import { buildApp } from '../dist/app.js';
import { migrateDatabase } from '../dist/database.js';
import { createNativeAuthenticator } from '../dist/native-auth.js';
const connectionString = process.env.TEST_DATABASE_URL;

test('email confirmation and password recovery consume bound, expiring codes and revoke all sessions', {
  skip: !connectionString && 'Set TEST_DATABASE_URL for PostgreSQL integration checks',
}, async context => {
  const schema = 'test_' + randomUUID().replaceAll('-', '');
  const admin = new pg.Pool({ connectionString });
  await admin.query(`CREATE SCHEMA ${schema}`);
  const pool = new pg.Pool({ connectionString, options: '-c search_path=' + schema });
  const mail = [];
  let failDelivery = false;
  let failures = 0;
  let releaseDelivery;
  const deliveryGate = new Promise(resolve => { releaseDelivery = resolve; });
  const authenticate = createNativeAuthenticator(pool);
  const app = await buildApp({ checkDatabase: async () => {}, resolveGame: async () => null,
    resolveGameById: async () => null, nativeAuthPool: pool, accounts: { pool, authenticate },
    sendAccountEmail: async message => {
      if (failDelivery) { ++failures; throw new Error('test delivery failed'); }
      mail.push(message);
      if (message.to.startsWith('slow-')) await deliveryGate;
    },
  });
  context.after(async () => {
    releaseDelivery();
    await app.close(); await pool.end();
    await admin.query(`DROP SCHEMA ${schema} CASCADE`); await admin.end();
  });
  await migrateDatabase(pool);
  const request = (method, url, payload, token) => app.inject({ method, url, payload,
    headers: token ? { authorization: `Bearer ${token}` } : {} });
  const waitForMail = async (to, purpose, previous) => {
    for (let attempt = 0; attempt < 200; attempt++) {
      const found = mail.slice(previous).find(message => message.to === to && message.purpose === purpose);
      if (found) return found;
      await new Promise(resolve => setTimeout(resolve, 10));
    }
    assert.fail('Expected a recovery email from the local test transport');
  };
  const credentials = { email: 'recovery@example.test', password: 'a-test-password' };
  const register = async email => {
    const response = await request('POST', '/v1/auth/register', { ...credentials, email });
    assert.equal(response.statusCode, 201); return response.json();
  };
  const owner = await register(credentials.email);
  const peer = await register('peer@example.test');
  assert.equal(owner.emailVerified, false);
  const verification = '/v1/auth/email';
  assert.equal((await request('GET', verification)).statusCode, 401);
  assert.deepEqual((await request('GET', verification, undefined, owner.accessToken)).json(),
    { emailVerified: false, deliveryConfigured: true });
  assert.equal((await request('POST', verification + '/request', {}, owner.accessToken)).statusCode, 202);
  assert.equal(mail.length, 1);
  const verifyCode = mail[0].code;
  assert.match(verifyCode, /^ce_[A-Za-z0-9_-]{43}$/);
  const stored = (await pool.query('SELECT token_hash FROM account_email_challenges')).rows[0];
  assert.equal(stored.token_hash.toString('hex'), createHash('sha256').update(verifyCode).digest('hex'));
  assert.equal((await request('POST', verification + '/request', {}, owner.accessToken)).statusCode, 202);
  assert.equal(mail.length, 1);
  assert.equal((await request('POST', verification + '/confirm', { code: verifyCode })).statusCode, 401);
  assert.equal((await request('POST', verification + '/confirm', { code: verifyCode }, peer.accessToken)).statusCode, 400);
  assert.equal((await request('POST', verification + '/confirm', { code: verifyCode }, owner.accessToken)).statusCode, 204);
  assert.equal((await request('POST', verification + '/confirm', { code: verifyCode }, owner.accessToken)).statusCode, 400);
  assert.equal((await request('GET', verification, undefined, owner.accessToken)).json().emailVerified, true);
  assert.equal((await request('POST', verification + '/request', {}, peer.accessToken)).statusCode, 202);
  const expiredVerify = mail.at(-1).code;
  await pool.query("UPDATE account_email_challenges SET expires_at = clock_timestamp() - interval '1 second'");
  assert.equal((await request('POST', verification + '/confirm', { code: expiredVerify }, peer.accessToken)).statusCode, 400);

  const reset = '/v1/auth/password-reset';
  const unknown = await request('POST', reset + '/request', { email: 'unknown@example.test' });
  const known = await request('POST', reset + '/request', { email: credentials.email.toUpperCase() });
  assert.equal(known.statusCode, 202);
  assert.equal(known.body, unknown.body);
  assert.equal(known.headers['cache-control'], 'no-store');
  const resetCode = (await waitForMail(credentials.email, 'reset', 0)).code;
  assert.equal(mail.at(-1).purpose, 'reset');
  assert.equal(mail.at(-1).to, credentials.email);
  const second = (await request('POST', '/v1/auth/login', credentials)).json();
  const nextPassword = 'a-new-test-password';
  assert.equal((await request('POST', reset, { code: expiredVerify, password: nextPassword })).statusCode, 400);
  const concurrent = await Promise.all(Array.from({ length: 3 }, () => request('POST', reset, { code: resetCode, password: nextPassword })));
  assert.deepEqual(concurrent.map(response => response.statusCode).sort(), [204, 400, 400]);
  assert.equal(await authenticate('Bearer ' + owner.accessToken), null);
  assert.equal(await authenticate('Bearer ' + second.accessToken), null);
  assert.ok(await authenticate('Bearer ' + peer.accessToken));
  assert.equal((await request('POST', '/v1/auth/login', credentials)).statusCode, 401);
  const newLogin = await request('POST', '/v1/auth/login', { ...credentials, password: nextPassword });
  assert.equal(newLogin.statusCode, 200);
  assert.equal(newLogin.json().emailVerified, true);
  assert.equal((await request('POST', reset, { code: resetCode, password: 'another-test-password' })).statusCode, 400);

  await request('POST', reset + '/request', { email: 'peer@example.test' });
  const expiredReset = (await waitForMail('peer@example.test', 'reset', 0)).code;
  await pool.query("UPDATE account_email_challenges SET expires_at = clock_timestamp() - interval '1 second'");
  assert.equal((await request('POST', reset, { code: expiredReset, password: nextPassword })).statusCode, 400);
  assert.ok(await authenticate('Bearer ' + peer.accessToken));

  const retry = await register('retry@example.test');
  failDelivery = true;
  assert.equal((await request('POST', verification + '/request', {}, retry.accessToken)).statusCode, 503);
  failDelivery = false;
  assert.equal((await request('POST', verification + '/request', {}, retry.accessToken)).statusCode, 202);
  assert.equal(mail.at(-1).to, 'retry@example.test');
  assert.equal((await request('POST', verification + '/confirm', { code: mail.at(-1).code }, retry.accessToken)).statusCode, 204);

  await pool.query("UPDATE account_email_challenges SET created_at = clock_timestamp() - interval '2 minutes'");
  const beforeRace = mail.length;
  await request('POST', reset + '/request', { email: credentials.email });
  const raceCode = (await waitForMail(credentials.email, 'reset', beforeRace)).code;
  const raced = await Promise.all([
    request('POST', reset, { code: raceCode, password: 'after-race-password' }),
    request('POST', '/v1/auth/login', { ...credentials, password: nextPassword }),
  ]);
  assert.equal(raced[0].statusCode, 204);
  assert.ok([200, 401].includes(raced[1].statusCode));
  if (raced[1].statusCode === 200) assert.equal(await authenticate('Bearer ' + raced[1].json().accessToken), null);
  assert.equal((await request('POST', '/v1/auth/login', { ...credentials, password: 'after-race-password' })).statusCode, 200);
  failDelivery = true;
  const failedKnown = await request('POST', reset + '/request', { email: credentials.email });
  const failedUnknown = await request('POST', reset + '/request', { email: 'absent@example.test' });
  assert.equal(failedKnown.statusCode, 202);
  assert.equal(failedUnknown.statusCode, 202);
  assert.equal(failedKnown.body, failedUnknown.body);
  for (let attempt = 0; failures < 2 && attempt < 200; attempt++)
    await new Promise(resolve => setTimeout(resolve, 10));
  assert.ok(failures >= 2); // includes the earlier authenticated delivery failure
  failDelivery = false;
  for (let index = 0; index < 4; index++) {
    const email = `slow-${index}@example.test`;
    await register(email);
    const queued = await app.inject({ method: 'POST', url: reset + '/request',
      remoteAddress: '127.0.0.2', payload: { email } });
    assert.equal(queued.statusCode, 202);
    await waitForMail(email, 'reset', 0);
  }
  const overloaded = await app.inject({ method: 'POST', url: reset + '/request',
    remoteAddress: '127.0.0.2', payload: { email: 'unknown@example.test' } });
  assert.equal(overloaded.statusCode, 429);
  assert.equal(overloaded.headers['retry-after'], '5');
  releaseDelivery();
});
