'use server';

import { cookies } from 'next/headers';
import { redirect } from 'next/navigation';
import { authenticationHeaders, platform, profileIdPattern, providerPattern, sessionCookie, sessionToken, validSession } from './platform';

async function openSession(form: FormData, registration: boolean) {
  const route = registration ? '/register' : '/login';
  const email = String(form.get('email') ?? '').trim();
  const password = String(form.get('password') ?? '');
  const displayName = String(form.get('displayName') ?? '').trim();
  if (!email || email.length > 254 || password.length < 12 || password.length > 128 || displayName.length > 64)
    redirect(`${route}?error=input`);

  const response = await platform(registration ? '/v1/auth/register' : '/v1/auth/login', {
    method: 'POST',
    headers: await authenticationHeaders(),
    body: JSON.stringify({ email, password, deviceName: 'Website', ...(registration && displayName ? { displayName } : {}) }),
  });
  if (!response.ok) {
    const errors: Record<number, string> = { 400: 'input', 401: 'credentials', 409: 'registration', 429: 'limit' };
    redirect(`${route}?error=${errors[response.status] ?? 'service'}`);
  }
  const data: unknown = await response.json().catch(() => null);
  if (!validSession(data)) redirect(`${route}?error=service`);
  const priorSession = await sessionToken();
  if (priorSession) await platform('/v1/auth/session', { method: 'DELETE', headers: { authorization: `Bearer ${priorSession}` } });
  (await cookies()).set(sessionCookie, data.accessToken, {
    httpOnly: true, secure: process.env.NODE_ENV === 'production', sameSite: 'lax', path: '/', maxAge: data.expiresIn,
  });
  redirect('/account');
}

export async function login(form: FormData) {
  await openSession(form, false);
}

export async function register(form: FormData) {
  await openSession(form, true);
}

export async function logout() {
  const token = await sessionToken();
  (await cookies()).delete(sessionCookie);
  if (token) await platform('/v1/auth/session', { method: 'DELETE', headers: { authorization: `Bearer ${token}` } });
  redirect('/login');
}

export async function setVisibility(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const visibility = form.get('visibility');
  if (visibility !== 'public' && visibility !== 'friends' && visibility !== 'private') redirect('/account?error=visibility');
  const response = await platform('/v1/me/profile', {
    method: 'PATCH', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({ visibility }),
  });
  if (response.status === 401) redirect('/login');
  redirect(response.ok ? '/account?saved=1' : '/account?error=visibility');
}

export async function saveProfileAppearance(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const upload = async (name: string, remove: string) => {
    const value = form.get(name);
    if (form.get(remove) === 'on') return null;
    if (!(value instanceof File) || value.size === 0) return undefined;
    if (value.size > 2 * 1024 * 1024) redirect('/account?error=appearance');
    return Buffer.from(await value.arrayBuffer()).toString('base64');
  };
  const favoriteGenres = form.getAll('favoriteGenres').map(String);
  if (favoriteGenres.length > 6) redirect('/account?error=appearance');
  const response = await platform('/v1/me/profile-customization', {
    method: 'PUT', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({ summary: String(form.get('summary') ?? ''), theme: String(form.get('theme') ?? 'midnight'),
      favoriteGenres, showFriends: form.get('showFriends') === 'on',
      avatarUpload: await upload('avatarUpload', 'removeAvatar'), coverUpload: await upload('coverUpload', 'removeCover'),
    }),
  });
  if (response.status === 401) redirect('/login');
  redirect(response.ok ? '/account?saved=appearance' : '/account?error=appearance');
}

export async function changeProfileFriend(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const profileId = String(form.get('profileId') ?? '');
  const action = String(form.get('action') ?? '');
  const relationshipId = String(form.get('relationshipId') ?? '');
  if (!profileIdPattern.test(profileId) || !['request', 'accept', 'remove'].includes(action)) redirect('/account');
  const response = await platform('/v1/me/friends/' + profileId, {
    method: 'POST', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({ action, ...(relationshipId ? { relationshipId } : {}) }),
  });
  if (response.status === 401) redirect('/login');
  redirect('/u/' + profileId + (response.status === 204 ? '' : '?error=friend'));
}

export async function setDisplayName(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const displayName = String(form.get('displayName') ?? '').normalize('NFC').trim();
  if (!displayName || [...displayName].length > 64 || /[\p{Cc}\p{Cs}\u202a-\u202e\u2066-\u2069]/u.test(displayName))
    redirect('/account?error=nickname');
  const response = await platform('/v1/me/profile', {
    method: 'PATCH', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({ displayName }),
  });
  if (response.status === 401) redirect('/login');
  redirect(response.ok ? '/account?saved=nickname' : '/account?error=nickname');
}

export async function setActivityVisibility(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const response = await platform('/v1/me/activity-visibility', {
    method: 'PUT', headers: { authorization: `Bearer ${token}`, 'content-type': 'application/json' },
    body: JSON.stringify({
      sharePlayTime: form.get('sharePlayTime') === 'on',
      shareLauncherActivity: form.get('shareLauncherActivity') === 'on',
    }),
  });
  if (response.status === 401) redirect('/login');
  redirect(response.ok ? '/account?saved=activity' : '/account?error=activity');
}

export async function requestPasswordRecovery(form: FormData) {
  const email = String(form.get('email') ?? '').trim();
  if (!email || email.length > 254) redirect('/recover?error=input');
  const response = await platform('/v1/auth/password-reset/request', {
    method: 'POST', headers: await authenticationHeaders(), body: JSON.stringify({ email }),
  });
  redirect(response.status === 202 ? '/recover?sent=1' : `/recover?error=${response.status === 429 ? 'limit' : 'service'}`);
}

export async function changeRecoveredPassword(form: FormData) {
  const code = String(form.get('code') ?? '').trim();
  const password = String(form.get('password') ?? '');
  if (!/^ce_[A-Za-z0-9_-]{43}$/.test(code) || password.length < 12 || password.length > 128)
    redirect('/recover?error=input');
  const response = await platform('/v1/auth/password-reset', {
    method: 'POST', headers: await authenticationHeaders(), body: JSON.stringify({ code, password }),
  });
  if (response.status !== 204)
    redirect(`/recover?error=${response.status === 400 ? 'code' : response.status === 429 ? 'limit' : 'service'}`);
  (await cookies()).delete(sessionCookie);
  redirect('/login?passwordReset=1');
}

export async function requestEmailConfirmation() {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const headers = await authenticationHeaders();
  headers.set('authorization', `Bearer ${token}`);
  const response = await platform('/v1/auth/email/request', { method: 'POST', headers, body: '{}' });
  if (response.status === 401) redirect('/login');
  redirect(`/account?security=${response.status === 202 ? 'email-sent' : response.status === 429 ? 'limit' : 'service'}`);
}

export async function confirmAccountEmail(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const code = String(form.get('code') ?? '').trim();
  if (!/^ce_[A-Za-z0-9_-]{43}$/.test(code)) redirect('/account?security=code');
  const headers = await authenticationHeaders();
  headers.set('authorization', `Bearer ${token}`);
  const response = await platform('/v1/auth/email/confirm', { method: 'POST', headers, body: JSON.stringify({ code }) });
  if (response.status === 401) redirect('/login');
  redirect(`/account?security=${response.status === 204 ? 'verified' : response.status === 400 ? 'code' : response.status === 429 ? 'limit' : 'service'}`);
}

export async function revokeAccountDevice(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const id = String(form.get('sessionId') ?? '');
  if (id && !profileIdPattern.test(id)) redirect('/account?security=input');
  const response = await platform('/v1/auth/sessions' + (id ? '/' + id : ''), {
    method: 'DELETE', headers: { authorization: `Bearer ${token}` },
  });
  if (response.status === 204) {
    const current = await platform('/v1/me', { headers: { authorization: `Bearer ${token}` } });
    if (current.status === 401) {
      (await cookies()).delete(sessionCookie);
      redirect('/login');
    }
  }
  if (response.status === 401) redirect('/login');
  redirect(`/account?security=${response.status === 204 ? 'devices-updated' : 'service'}`);
}

export async function deleteAccount(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const profileId = String(form.get('profileId') ?? '');
  const password = String(form.get('password') ?? '');
  const confirmation = form.get('confirmation');
  if (!profileIdPattern.test(profileId) || password.length < 12 || password.length > 128 || confirmation !== 'DELETE')
    redirect('/account?security=input');
  const headers = await authenticationHeaders();
  headers.set('authorization', `Bearer ${token}`);
  const response = await platform('/v1/me', { method: 'DELETE', headers, body: JSON.stringify({ profileId, password }) });
  if (response.status === 204) {
    (await cookies()).delete(sessionCookie);
    redirect('/login?deleted=1');
  }
  if (response.status === 401) {
    (await cookies()).delete(sessionCookie);
    redirect('/login');
  }
  redirect(`/account?security=${response.status === 403 ? 'password' : response.status === 409 ? 'identity' : response.status === 429 ? 'limit' : 'service'}`);
}

export async function unlinkAccountProvider(form: FormData) {
  const token = await sessionToken();
  if (!token) redirect('/login');
  const profileId = String(form.get('profileId') ?? '');
  const provider = String(form.get('provider') ?? '');
  const subject = String(form.get('subject') ?? '');
  const password = String(form.get('password') ?? '');
  if (!profileIdPattern.test(profileId) || !providerPattern.test(provider) || !subject || subject.length > 255
      || password.length < 12 || password.length > 128 || form.get('confirmation') !== 'UNLINK')
    redirect('/account?security=input');
  const headers = await authenticationHeaders();
  headers.set('authorization', `Bearer ${token}`);
  const response = await platform('/v1/me/providers/' + provider, {
    method: 'DELETE', headers, body: JSON.stringify({ profileId, password, subject }),
  });
  if (response.status === 401) redirect('/login');
  redirect(`/account?security=${response.status === 204 ? 'provider-disconnected' : response.status === 403 ? 'password' : response.status === 409 ? 'identity' : response.status === 429 ? 'limit' : 'service'}`);
}
