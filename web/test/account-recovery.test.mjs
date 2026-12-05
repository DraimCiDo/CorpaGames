import assert from 'node:assert/strict';
import { randomUUID } from 'node:crypto';
import test from 'node:test';
const origin = process.env.TEST_WEB_ORIGIN;
// A local test fixture may provide a mailbox. Production APIs never expose codes.
const mailbox = process.env.TEST_ACCOUNT_MAILBOX_URL;

test('website confirms email and resets a password without putting codes or credentials in URLs', {
  skip: !origin || !mailbox,
}, async () => {
  const request = (path, options) => fetch(new URL(path, origin), { redirect: 'manual', ...options });
  const submit = async (path, values, cookie, marker = '') => {
    const page = await request(path, { headers: cookie ? { cookie } : {} });
    assert.equal(page.status, 200);
    const forms = [...(await page.text()).matchAll(/<form\b[\s\S]*?<\/form>/g)];
    const selected = forms.find(form => form[0].includes(marker));
    const action = selected?.[0].match(/name="(\$ACTION_ID_\w+)"/)?.[1];
    assert.ok(action);
    const body = new FormData(); body.set(action, '');
    for (const [name, value] of Object.entries(values)) body.set(name, value);
    return request(path, { method: 'POST', body, headers: { origin, ...(cookie ? { cookie } : {}) } });
  };
  const email = `recover-${randomUUID()}@example.test`;
  const password = 'a-test-password';
  const registration = await submit('/register', { email, password });
  assert.equal(registration.status, 303);
  const cookie = registration.headers.getSetCookie().find(value => value.startsWith('__Host-corpagames='))?.split(';')[0];
  assert.ok(cookie);
  const sent = await submit('/account', {}, cookie, 'Получить код подтверждения');
  assert.equal(sent.headers.get('location'), '/account?security=email-sent');
  const messages = async () => (await (await fetch(mailbox)).json()).filter(message => message.to === email);
  const verifyCode = (await messages()).find(message => message.purpose === 'verify').code;
  const confirmed = await submit('/account', { code: verifyCode }, cookie, 'Подтвердить почту');
  assert.equal(confirmed.headers.get('location'), '/account?security=verified');
  assert.ok((await (await request('/account', { headers: { cookie } })).text()).includes('Почта подтверждена'));
  const reset = await submit('/recover', { email }, null, 'Получить код');
  assert.equal(reset.headers.get('location'), '/recover?sent=1');
  let code;
  for (let attempt = 0; attempt < 100; attempt++) {
    code = (await messages()).find(message => message.purpose === 'reset')?.code;
    if (code) break;
    await new Promise(resolve => setTimeout(resolve, 20));
  }
  assert.ok(code);
  const nextPassword = 'a-new-test-password';
  const changed = await submit('/recover', { code, password: nextPassword }, null, 'Изменить пароль');
  assert.equal(changed.headers.get('location'), '/login?passwordReset=1');
  assert.equal((await request('/v1/me', { headers: { authorization: 'Bearer ' + cookie.split('=')[1] } })).status, 401);
  const oldLogin = await submit('/login', { email, password });
  assert.equal(oldLogin.headers.get('location'), '/login?error=credentials');
  const newLogin = await submit('/login', { email, password: nextPassword });
  assert.equal(newLogin.headers.get('location'), '/account');
  const replay = await submit('/recover', { code, password: nextPassword }, null, 'Изменить пароль');
  assert.equal(replay.headers.get('location'), '/recover?error=code');
});
