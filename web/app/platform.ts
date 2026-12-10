import type { Customization } from './profile-options';
import { isIP } from 'node:net';
import { cookies, headers } from 'next/headers';

export const sessionCookie = process.env.NODE_ENV === 'production' ? '__Host-corpagames' : 'corpagames';
export const providerPattern = /^[a-z][a-z0-9_-]{0,31}$/;
export const profileIdPattern = /^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/i;
const tokenPattern = /^cg_[A-Za-z0-9_-]{43}$/;

type Profile = { profileId: string; displayName: string | null };
export type PublicActivity = { online: boolean; game: { id: string; title: string } | null };
export type PublicProfile = Profile & { playTimeMilliseconds?: number; activity?: PublicActivity; memberSince: string; customization?: Customization;
  social?: { friendCount: number; friends: Profile[] };
  relationship?: { relation: 'self' | 'friend' | 'incoming' | 'outgoing' | 'none'; relationshipId: string | null };
  games?: { gameId: string; title: string; milliseconds: number; lastPlayedAtMs: number }[] };
export type AccountProfile = Profile & { visibility: 'public' | 'friends' | 'private' };

export function publicProfilePath(profileId: string) {
  return `/u/${profileId.toLowerCase()}`;
}

export function publicProfileUrl(profileId: string) {
  const origin = process.env.WEB_PUBLIC_ORIGIN;
  const path = publicProfilePath(profileId);
  return origin ? new URL(path, origin).href : path;
}

export async function platform(path: string, init?: RequestInit) {
  const api = process.env.PLATFORM_API_URL ?? 'http://127.0.0.1:3000';
  try {
    return await fetch(new URL(path, api), {
      ...init,
      cache: 'no-store',
      redirect: 'error',
      signal: init?.signal ?? AbortSignal.timeout(6000),
    });
  } catch {
    return new Response(null, { status: 503 });
  }
}

export async function sessionToken() {
  const value = (await cookies()).get(sessionCookie)?.value;
  return value && tokenPattern.test(value) ? value : null;
}

export async function readAccount() {
  const token = await sessionToken();
  if (!token) return { status: 401 as const };
  const response = await platform('/v1/me', { headers: { authorization: `Bearer ${token}` } });
  if (!response.ok) return { status: response.status };
  return { status: 200 as const, profile: await response.json() as AccountProfile };
}

export async function authenticationHeaders() {
  const headersOut = new Headers({ 'content-type': 'application/json' });
  const source = (await headers()).get('x-forwarded-for')?.trim();
  if (source && isIP(source)) headersOut.set('x-forwarded-for', source);
  return headersOut;
}

export function validSession(data: unknown): data is { accessToken: string; expiresIn: number } {
  if (!data || typeof data !== 'object' || !('accessToken' in data) || !('expiresIn' in data)) return false;
  return typeof data.accessToken === 'string' && tokenPattern.test(data.accessToken)
    && typeof data.expiresIn === 'number' && Number.isInteger(data.expiresIn) && data.expiresIn > 0 && data.expiresIn <= 86400;
}
