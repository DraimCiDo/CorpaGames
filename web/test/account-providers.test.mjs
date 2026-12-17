import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import test from 'node:test';
const origin = process.env.TEST_WEB_ORIGIN;
const fixture = process.env.TEST_PROVIDER_FIXTURE_URL;

test('website confirms disconnect with a password and keeps the current account signed in', { skip: !origin || !fixture }, async () => {
  const request = (path, options) => fetch(new URL(path, origin), { redirect: 'manual', ...options });
  const submit = async (path, values, cookie, marker = '') => {
    const page = await request(path, { headers: cookie ? { cookie } : {} });
    const forms = [...(await page.text()).matchAll(/<form\b[\s\S]*?<\/form>/g)];
    const action = forms.find(form => form[0].includes(marker))?.[0].match(/name="(\$ACTION_ID_\w+)"/)?.[1];
    assert.ok(action);
    const body = new FormData(); body.set(action, '');
    for (const [name,value] of Object.entries(values)) body.set(name,value);
    return request(path, { method: 'POST', body, headers: { origin, ...(cookie ? { cookie } : {}) } });
  };
  const password = 'a-test-password';
  const email = `providers-${randomUUID()}@example.test`;
  const registered = await submit('/register', { email, password });
  const cookie = registered.headers.getSetCookie().find(value => value.startsWith('__Host-corpagames='))?.split(';')[0];
  assert.ok(cookie);
  const headers = { authorization: 'Bearer ' + cookie.split('=')[1] };
  const profile = await (await request('/v1/me', { headers })).json();
  const linked = await fetch(fixture, { method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ profileId: profile.profileId }) });
  assert.equal(linked.status, 200);
  const { provider, subject } = await linked.json();
  assert.ok((await (await request('/account', { headers: { cookie } })).text()).includes(subject));
  const draft = { profileId: profile.profileId, provider, subject, password, confirmation: 'UNLINK' };
  const missing = await submit('/account', { ...draft, confirmation: '' }, cookie, 'Подтвердить отвязку');
  assert.equal(missing.headers.get('location'), '/account?security=input');
  const wrong = await submit('/account', { ...draft, password: 'a-wrong-password' }, cookie, 'Подтвердить отвязку');
  assert.equal(wrong.headers.get('location'), '/account?security=password');
  assert.equal((await (await request('/v1/me/providers', { headers })).json()).providers.length, 1);
  const removed = await submit('/account', draft, cookie, 'Подтвердить отвязку');
  assert.equal(removed.headers.get('location'), '/account?security=provider-disconnected');
  assert.deepEqual((await (await request('/v1/me/providers', { headers })).json()).providers, []);
  assert.equal((await request('/v1/me', { headers })).status, 200);
});
