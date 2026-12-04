import type { FastifyInstance, FastifyRequest } from 'fastify';
import type { Pool } from 'pg';
import type { WebSocket } from 'ws';
import { readAccount } from './accounts.js';
import type { AccountAuthenticator } from './oidc.js';

export function registerChatNotifications(app: FastifyInstance, pool: Pool, authenticate: AccountAuthenticator) {
  const profiles = new WeakMap<FastifyRequest, string>();
  const listeners = new Map<string, Set<() => void>>();

  app.route({
    method: 'GET',
    url: '/v1/me/chat-notifications',
    schema: { hide: true },
    async preValidation(request, reply) {
      reply.header('cache-control', 'no-store');
      const identity = await authenticate(request.headers.authorization);
      if (!identity) return reply.header('www-authenticate', 'Bearer').code(401).send({ status: 'unauthenticated' });
      if (!identity.scopes.includes('profile')) return reply.code(403).send({ status: 'forbidden' });
      try {
        const profile = await readAccount(pool, identity);
        if (!profile) return reply.code(404).send({ status: 'not_found' });
        profiles.set(request, profile.profileId);
      } catch {
        return reply.code(503).send({ status: 'unavailable' });
      }
    },
    handler: (_request, reply) => reply.code(426).send({ status: 'upgrade_required' }),
    wsHandler(socket: WebSocket, request) {
      const owner = profiles.get(request);
      if (!owner) {
        socket.close(1008);
        return;
      }

      let alive = true;
      let checking = false;
      let changed = false;
      const subscribers = listeners.get(owner) ?? new Set<() => void>();
      listeners.set(owner, subscribers);
      const verify = async (notify: boolean) => {
        if (checking || socket.readyState !== socket.OPEN) return;
        checking = true;
        try {
          const identity = await authenticate(request.headers.authorization);
          if (!identity?.scopes.includes('profile')) socket.close(1008);
          else if (socket.readyState === socket.OPEN) {
            if (changed) {
              changed = false;
              socket.send('{"type":"chat_changed"}');
            }
            if (!notify) socket.ping();
          }
        } catch {
          socket.close(1011);
        } finally {
          checking = false;
        }
      };
      const notify = () => {
        changed = true;
        void verify(true);
      };
      subscribers.add(notify);
      const heartbeat = setInterval(() => {
        if (!alive) socket.terminate();
        else if (!checking) {
          alive = false;
          void verify(false);
        }
      }, 30_000);
      heartbeat.unref();
      socket.on('pong', () => { alive = true; });
      socket.on('message', () => socket.close(1008));
      socket.on('error', () => socket.terminate());
      socket.once('close', () => {
        clearInterval(heartbeat);
        subscribers.delete(notify);
        if (!subscribers.size) listeners.delete(owner);
      });
    },
  });

  return (...owners: string[]) => {
    for (const owner of owners)
      for (const notify of listeners.get(owner) ?? []) notify();
  };
}
