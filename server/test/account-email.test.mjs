import assert from 'node:assert/strict';
import { test } from 'node:test';
import { configuredAccountEmail } from '../dist/account-email.js';

test('configured email transport sends bounded plaintext codes without following redirects', async () => {
  assert.equal(configuredAccountEmail({}), undefined);
  assert.throws(() => configuredAccountEmail({ ACCOUNT_EMAIL_API_KEY: 'test' }));
  assert.throws(() => configuredAccountEmail({ ACCOUNT_EMAIL_API_KEY: 'test', ACCOUNT_EMAIL_FROM: 'bad\r\nsender' }));
  const calls = [];
  const send = configuredAccountEmail({ ACCOUNT_EMAIL_API_KEY: 'test-key', ACCOUNT_EMAIL_FROM: 'CorpaGames <noreply@example.test>' },
    async (...args) => { calls.push(args); return new Response('{}'); });
  await send({ to: 'player@example.test', purpose: 'reset', code: 'ce_' + 'x'.repeat(43) });
  const [url, options] = calls[0];
  assert.equal(url, 'https://api.resend.com/emails');
  assert.equal(options.redirect, 'error');
  const body = JSON.parse(options.body);
  assert.deepEqual(body.to, ['player@example.test']);
  assert.ok(body.text.includes('15 minutes') && body.text.includes('ce_' + 'x'.repeat(43)));
  const failing = configuredAccountEmail({ ACCOUNT_EMAIL_API_KEY: 'test-key', ACCOUNT_EMAIL_FROM: 'noreply@example.test' },
    async () => new Response('private provider response', { status: 500 }));
  await assert.rejects(() => failing({ to: 'player@example.test', purpose: 'verify', code: 'secret-code' }),
    { message: 'Account email delivery failed' });
});
