import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import test from 'node:test';

const origin = process.env.TEST_WEB_ORIGIN;

test('website and launcher API share an account, profile and visibility', { skip: !origin }, async () => {
  const request = (path, options) => fetch(new URL(path, origin), { redirect: 'manual', ...options });
  async function submit(path, values, cookie, formIndex = 0) {
    const headers = cookie ? { cookie } : {};
    const page = await request(path, { headers });
    assert.equal(page.status, 200);
    const forms = [...(await page.text()).matchAll(/<form\b[\s\S]*?<\/form>/g)];
    const action = forms[formIndex]?.[0].match(/name="(\$ACTION_ID_\w+)"/)?.[1];
    assert.ok(action, 'Expected a server-rendered form action');
    const body = new FormData();
    body.set(action, '');
    for (const [name, value] of Object.entries(values)) body.set(name, value);
    return request(path, { method: 'POST', headers: { ...headers, origin }, body });
  }

  const email = `web-${randomUUID()}@example.test`;
  const password = `test-${randomUUID()}`;
  const displayName = 'CorpaGames integration player';
  const registration = await submit('/register', { email, password, displayName });
  assert.equal(registration.status, 303);
  assert.equal(registration.headers.get('location'), '/account');
  const session = registration.headers.getSetCookie().find((value) => value.startsWith('__Host-corpagames='));
  assert.ok(session);
  assert.match(session, /; Secure/i);
  assert.match(session, /; HttpOnly/i);
  assert.match(session, /; SameSite=Lax/i);
  const cookie = session.split(';')[0];

  const launcher = await request('/v1/auth/login', {
    method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ email, password }),
  });
  assert.equal(launcher.status, 200);
  const { profile, accessToken } = await launcher.json();
  assert.equal(profile.visibility, 'public');
  assert.equal(profile.displayName, displayName);
  const profilePath = `/u/${profile.profileId}`;

  const account = await request('/account', { headers: { cookie } });
  assert.equal(account.status, 200);
  const accountPage = await account.text();
  assert.ok(accountPage.includes(`${origin}${profilePath}`));
  assert.ok(!accountPage.includes(cookie.split('=')[1]));
  const publicProfile = await request(profilePath);
  assert.equal(publicProfile.status, 200);
  const publicPage = await publicProfile.text();
  assert.ok(publicPage.includes(displayName));
  assert.ok(!publicPage.includes(email));
  assert.ok(!publicPage.includes(accessToken));

  const hidden = await submit('/account', { visibility: 'private' }, cookie);
  assert.equal(hidden.status, 303);
  assert.equal((await request(profilePath)).status, 404);
  assert.equal((await request(`/v1/profiles/${profile.profileId}`)).status, 404);

  const logout = await submit('/account', {}, cookie, 1);
  assert.equal(logout.status, 303);
  const revoked = await request('/v1/me', { headers: { authorization: `Bearer ${cookie.split('=')[1]}` } });
  assert.equal(revoked.status, 401);
  assert.equal((await request('/v1/me', { headers: { authorization: `Bearer ${accessToken}` } })).status, 200);

  const login = await submit('/login', { email, password });
  assert.equal(login.status, 303);
  assert.equal(login.headers.get('location'), '/account');
  const loginCookie = login.headers.getSetCookie().find((value) => value.startsWith('__Host-corpagames='))?.split(';')[0];
  assert.ok(loginCookie);
  const reopened = await submit('/account', { visibility: 'public' }, loginCookie);
  assert.equal(reopened.status, 303);
  assert.equal((await request(profilePath)).status, 200);
});
