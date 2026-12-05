import rateLimit from '@fastify/rate-limit';
import type { FastifyInstance } from 'fastify';
import type { Pool } from 'pg';
import { listNativeSessions, registerNativeAccount, revokeNativeDevice, revokeNativeSession, signInNativeAccount } from './native-auth.js';

import type { SendAccountEmail } from './account-email.js';
import { consumeEmailCode, nativeEmailAccount, requestAccountEmail, requestPasswordReset } from './account-recovery.js';

const email = { type: 'string', format: 'email', maxLength: 254 };
const password = { type: 'string', minLength: 12, maxLength: 128 };
const credentials = { email, password, deviceName: { type: 'string', minLength: 1, maxLength: 80, pattern: '^[^\\x00-\\x1f\\x7f]+$' } };
type Credentials = { email: string; password: string; displayName?: string; deviceName?: string };

export async function registerNativeAuth(app: FastifyInstance, pool: Pool, sendEmail?: SendAccountEmail) {
  await app.register(rateLimit, { global: false });
  let passwordOperations = 0;
  const recoveryMail = new Set<Promise<void>>();
  app.addHook('onClose', async () => { await Promise.allSettled([...recoveryMail]); });
  async function withPasswordSlot<T>(operation: () => Promise<T>) {
    if (passwordOperations >= 4) return undefined;
    ++passwordOperations;
    try {
      return await operation();
    } finally {
      --passwordOperations;
    }
  }
  const limits = { bodyLimit: 3072, config: { rateLimit: { max: 12, timeWindow: '1 minute' } } };
  app.post<{ Body: Credentials }>('/v1/auth/register', {
    ...limits,
    schema: { body: { type: 'object', additionalProperties: false, required: ['email', 'password'],
      properties: { ...credentials, displayName: { type: 'string', minLength: 1, maxLength: 64 } } } },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    const { email, password, displayName } = request.body;
    const name = displayName === undefined ? null : displayName.normalize('NFC').trim();
    if (name !== null && (!name || [...name].length > 64 || /[\p{Cc}\p{Cs}\u202a-\u202e\u2066-\u2069]/u.test(name))) {
      return reply.code(400).send({ status: 'invalid_display_name' });
    }
    const result = await withPasswordSlot(() => registerNativeAccount(pool, email.toLowerCase(), password, name, request.body.deviceName?.trim() || undefined));
    if (result === undefined) return reply.header('retry-after', '1').code(429).send({ status: 'retry_later' });
    if (!result) return reply.code(409).send({ status: 'registration_unavailable' });
    return reply.code(201).send(result);
  });

  app.post<{ Body: Credentials }>('/v1/auth/login', {
    ...limits,
    schema: { body: { type: 'object', additionalProperties: false, required: ['email', 'password'], properties: credentials } },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    const { email, password } = request.body;
    const result = await withPasswordSlot(() => signInNativeAccount(pool, email.toLowerCase(), password, request.body.deviceName?.trim() || undefined));
    if (result === undefined) return reply.header('retry-after', '1').code(429).send({ status: 'retry_later' });
    if (!result) return reply.code(401).send({ status: 'invalid_credentials' });
    return result;
  });

  const security = [{ platformBearer: [] }];
  const code = { type: 'string', pattern: '^ce_[A-Za-z0-9_-]{43}$' };
  const emailLimits = { bodyLimit: 3072, config: { rateLimit: { max: 6, timeWindow: '1 hour' } } };
  const noStore = async (_request: unknown, reply: import('fastify').FastifyReply) => { reply.header('cache-control', 'no-store'); };
  app.get('/v1/auth/email', { schema: { security }, onRequest: noStore }, async (request, reply) => {
    const account = await nativeEmailAccount(pool, request.headers.authorization);
    if (!account) return reply.code(401).send({ status: 'unauthenticated' });
    return { emailVerified: account.emailVerified, deliveryConfigured: Boolean(sendEmail) };
  });
  app.post('/v1/auth/email/request', { ...emailLimits, schema: { security }, onRequest: noStore }, async (request, reply) => {
    const account = await nativeEmailAccount(pool, request.headers.authorization);
    if (!account) return reply.code(401).send({ status: 'unauthenticated' });
    if (!sendEmail) return reply.code(503).send({ status: 'email_unavailable' });
    try { await requestAccountEmail(pool, account.id, 'verify', sendEmail); }
    catch { return reply.code(503).send({ status: 'email_unavailable' }); }
    return reply.code(202).send({ status: 'email_requested' });
  });
  app.post<{ Body: { code: string } }>('/v1/auth/email/confirm', {
    ...limits, onRequest: noStore, schema: { security, body: { type: 'object', additionalProperties: false,
      required: ['code'], properties: { code } } },
  }, async (request, reply) => {
    if (!await nativeEmailAccount(pool, request.headers.authorization))
      return reply.code(401).send({ status: 'unauthenticated' });
    if (!await consumeEmailCode(pool, request.body.code, undefined, request.headers.authorization))
      return reply.code(400).send({ status: 'invalid_code' });
    return reply.code(204).send();
  });
  app.post<{ Body: { email: string } }>('/v1/auth/password-reset/request', {
    ...emailLimits, onRequest: noStore, schema: { body: { type: 'object', additionalProperties: false,
      required: ['email'], properties: { email } } },
  }, async (request, reply) => {
    if (!sendEmail) return reply.code(503).send({ status: 'email_unavailable' });
    // Reply before looking up the address or contacting the provider. Neither
    // delivery failures nor provider latency may reveal whether an account exists.
    if (recoveryMail.size >= 4)
      return reply.header('retry-after', '5').code(429).send({ status: 'retry_later' });
    const delivery = Promise.resolve().then(() => requestPasswordReset(pool, request.body.email.toLowerCase(), sendEmail))
      .catch(() => { request.log.warn('Account recovery email delivery failed'); })
      .finally(() => { recoveryMail.delete(delivery); });
    recoveryMail.add(delivery);
    return reply.code(202).send({ status: 'email_requested' });
  });
  app.post<{ Body: { code: string; password: string } }>('/v1/auth/password-reset', {
    ...limits, onRequest: noStore, schema: { body: { type: 'object', additionalProperties: false,
      required: ['code', 'password'], properties: { code, password } } },
  }, async (request, reply) => {
    const changed = await withPasswordSlot(() => consumeEmailCode(pool, request.body.code, request.body.password));
    if (changed === undefined) return reply.header('retry-after', '1').code(429).send({ status: 'retry_later' });
    if (!changed) return reply.code(400).send({ status: 'invalid_code' });
    return reply.code(204).send();
  });
  app.get('/v1/auth/sessions', { schema: { security } }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    const sessions = await listNativeSessions(pool, request.headers.authorization);
    return sessions ?? reply.code(401).send({ status: 'unauthenticated' });
  });
  app.delete('/v1/auth/sessions', { schema: { security } }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    if (!await revokeNativeDevice(pool, request.headers.authorization))
      return reply.code(401).send({ status: 'unauthenticated' });
    return reply.code(204).send();
  });
  app.delete<{ Params: { sessionId: string } }>('/v1/auth/sessions/:sessionId', {
    schema: { security, params: { type: 'object', required: ['sessionId'],
      properties: { sessionId: { type: 'string', format: 'uuid' } } } },
  }, async (request, reply) => {
    reply.header('cache-control', 'no-store');
    if (!await revokeNativeDevice(pool, request.headers.authorization, request.params.sessionId))
      return reply.code(401).send({ status: 'unauthenticated' });
    return reply.code(204).send();
  });

  app.delete('/v1/auth/session', { schema: { security: [{ platformBearer: [] }] } }, async (request, reply) => {
    if (!await revokeNativeSession(pool, request.headers.authorization)) {
      return reply.code(401).send({ status: 'unauthenticated' });
    }
    return reply.code(204).send();
  });
}
