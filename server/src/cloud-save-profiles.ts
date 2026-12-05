import { createPublicKey, verify } from 'node:crypto';
import { open } from 'node:fs/promises';
import type { FastifyInstance } from 'fastify';

export type SignedSaveProfiles = { payload: string; signature: string };
export type SaveProfileCatalog = () => Promise<SignedSaveProfiles>;
const maxEnvelopeBytes = 256 * 1024;

function decode(value: unknown, length?: number) {
  if (typeof value !== 'string' || !/^[A-Za-z0-9_-]+$/.test(value)) throw new Error('Invalid save profile encoding');
  const bytes = Buffer.from(value, 'base64url');
  if (bytes.toString('base64url') !== value || (length !== undefined && bytes.length !== length))
    throw new Error('Invalid save profile encoding');
  return bytes;
}

export function configuredSaveProfileCatalog(env: NodeJS.ProcessEnv): SaveProfileCatalog | undefined {
  const path = env.CLOUD_SAVE_PROFILES_FILE;
  if (!path) return undefined;
  const encoded = env.CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY;
  decode(encoded, 32);
  const key = createPublicKey({ key: { kty: 'OKP', crv: 'Ed25519', x: encoded! }, format: 'jwk' });

  return async () => {
    const file = await open(path, 'r');
    let bytes: Buffer;
    try {
      const buffer = Buffer.alloc(maxEnvelopeBytes + 1);
      let offset = 0;
      while (offset < buffer.length) {
        const { bytesRead } = await file.read(buffer, offset, buffer.length - offset, null);
        if (!bytesRead) break;
        offset += bytesRead;
      }
      if (offset > maxEnvelopeBytes) throw new Error('Save profile catalog exceeds its size limit');
      bytes = buffer.subarray(0, offset);
    } finally {
      await file.close();
    }
    const envelope = JSON.parse(bytes.toString('utf8')) as SignedSaveProfiles | null;
    const payload = decode(envelope?.payload);
    const signature = decode(envelope?.signature, 64);
    if (!verify(null, payload, key, signature)) throw new Error('Invalid save profile signature');
    const document = JSON.parse(payload.toString('utf8'));
    if (document?.schemaVersion !== 1 || !Array.isArray(document.profiles)
      || document.profiles.length < 1 || document.profiles.length > 128)
      throw new Error('Invalid save profile document');
    return { payload: envelope!.payload, signature: envelope!.signature };
  };
}

export function registerSaveProfiles(app: FastifyInstance, lookup: SaveProfileCatalog) {
  app.get('/v1/saves/profiles', {
    schema: { response: { 200: {
      type: 'object', required: ['payload', 'signature'],
      properties: { payload: { type: 'string' }, signature: { type: 'string' } },
    }, 503: {
      type: 'object', required: ['status'], properties: { status: { type: 'string' } },
    } } },
  }, async (_request, reply) => {
    reply.header('cache-control', 'no-store');
    try {
      return await lookup();
    } catch {
      return reply.code(503).send({ status: 'unavailable' });
    }
  });
}
