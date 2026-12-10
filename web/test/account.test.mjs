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
    const selected = typeof formIndex === 'string' ? forms.find(form => form[0].includes(formIndex)) : forms[formIndex];
    const action = selected?.[0].match(/name="(\$ACTION_ID_\w+)"/)?.[1];
    assert.ok(action, 'Expected a server-rendered form action');
    const body = new FormData();
    body.set(action, '');
    for (const [name, value] of Object.entries(values)) {
      for (const item of Array.isArray(value) ? value : [value]) body.append(name, item);
    }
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

  const renamed = 'Новое имя профиля';
  const nickname = await submit('/account', { displayName: renamed }, cookie, 'name="displayName"');
  assert.equal(nickname.headers.get('location'), '/account?saved=nickname');
  const renamedProfile = await request('/v1/profiles/' + profile.profileId);
  assert.equal((await renamedProfile.json()).displayName, renamed);
  const invalidNickname = await submit('/account', { displayName: '  ' }, cookie, 'name="displayName"');
  assert.equal(invalidNickname.headers.get('location'), '/account?error=nickname');

  const png = Buffer.from('iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAACXBIWXMAAAPoAAAD6AG1e1JrAAAADElEQVR4nGMwCasAAAHEAQNb/aiKAAAAAElFTkSuQmCC', 'base64');
  const appearance = await submit('/account', { summary: 'Люблю кооператив и стратегии', theme: 'violet',
    favoriteGenres: ['rpg', 'strategy'], showFriends: 'on', avatarUpload: new File([png], 'avatar.png', { type: 'image/png' }),
    coverUpload: new File([png], 'cover.png', { type: 'image/png' }) }, cookie, 'name="summary"');
  assert.equal(appearance.headers.get('location'), '/account?saved=appearance');
  const decorated = await (await request(profilePath)).text();
  assert.ok(decorated.includes('Люблю кооператив и стратегии'));
  assert.ok(decorated.includes('data:image/webp;base64,'));
  assert.ok(decorated.includes('theme-violet'));
  assert.ok(decorated.includes('Стратегии'));

  const gameId = process.env.TEST_PLAY_TIME_GAME_ID;
  if (gameId) {
    const startedAtMs = Date.now() - 60_000;
    const sessionId = randomUUID();
    const authorization = `Bearer ${accessToken}`;
    const sync = await request('/v1/me/play-time', {
      method: 'POST', headers: { authorization, 'content-type': 'application/json' },
      body: JSON.stringify({ intervals: [0, 1, 2].map((ordinal) => ({
        sessionId, ordinal, gameId, startedAtMs: startedAtMs + ordinal * 20_000, durationMs: 20_000,
      })) }),
    });
    assert.equal(sync.status, 204);
    const summary = await request('/v1/me/play-time', { headers: { authorization } });
    assert.equal(summary.status, 200);
    assert.equal((await summary.json()).totalMilliseconds, 60_000);
  }

  const account = await request('/account', { headers: { cookie } });
  assert.equal(account.status, 200);
  const accountPage = await account.text();
  assert.ok(accountPage.includes(`${origin}${profilePath}`));
  if (gameId) {
    assert.ok(accountPage.includes('Игровое время'));
    assert.ok(accountPage.includes('1 мин'));
  }
  assert.ok(!accountPage.includes(cookie.split('=')[1]));
  const publicProfile = await request(profilePath);
  assert.equal(publicProfile.status, 200);
  const publicPage = await publicProfile.text();
  assert.ok(publicPage.includes(renamed));
  assert.ok(!publicPage.includes(email));
  assert.ok(!publicPage.includes(accessToken));
  assert.ok(publicPage.includes('Скрыто'));
  assert.ok(!publicPage.includes('1 мин'));
  assert.ok(!publicPage.includes('Сейчас играет'));

  const presence = (currentGame) => request('/v1/me/launcher-presence', {
    method: 'PUT', headers: { authorization: `Bearer ${accessToken}`, 'content-type': 'application/json' },
    body: JSON.stringify({ gameId: currentGame }),
  });
  assert.equal((await presence(gameId ?? null)).status, 204);
  const optedIn = await submit('/account', { sharePlayTime: 'on', shareLauncherActivity: 'on' }, cookie, 'name="sharePlayTime"');
  assert.equal(optedIn.headers.get('location'), '/account?saved=activity');
  const sharedProfile = await (await request(profilePath)).text();
  assert.ok(sharedProfile.includes('Игровое время'));
  assert.ok(sharedProfile.includes(gameId ? 'Сейчас играет' : 'В сети'));
  if (gameId) {
    assert.ok(sharedProfile.includes('Example game'));
    assert.ok(sharedProfile.includes('1 мин'));
    assert.ok(sharedProfile.includes('Недавние игры'));
  }

  assert.equal((await presence(null)).status, 204);
  const afterStop = await (await request(profilePath)).text();
  assert.ok(afterStop.includes('В сети'));
  assert.ok(!afterStop.includes('Сейчас играет'));

  const timeOnly = await submit('/account', { sharePlayTime: 'on' }, cookie, 'name="sharePlayTime"');
  assert.equal(timeOnly.headers.get('location'), '/account?saved=activity');
  const limitedProfile = await (await request(profilePath)).text();
  assert.ok(limitedProfile.includes('Игровое время'));
  assert.ok(!limitedProfile.includes('В сети'));
  assert.ok(!limitedProfile.includes('Не в сети'));

  const otherRegistration = await request('/v1/auth/register', {
    method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ email: 'friend-' + email, password, displayName: 'Friend account' }),
  });
  assert.equal(otherRegistration.status, 201);
  const friend = await otherRegistration.json();
  const friendCookie = '__Host-corpagames=' + friend.accessToken;
  const relationshipAction = (token, peer, action, relationshipId) =>
    request('/v1/me/friends/' + peer, {
      method: 'POST', headers: { authorization: 'Bearer ' + token, 'content-type': 'application/json' },
      body: JSON.stringify({ action, relationshipId }),
    });
  assert.equal((await relationshipAction(friend.accessToken, profile.profileId, 'request')).status, 204);

  const friendsOnly = await submit('/account', { visibility: 'friends' }, cookie);
  assert.equal(friendsOnly.headers.get('location'), '/account?saved=1');
  assert.equal((await request(profilePath)).status, 404);
  assert.equal((await request(profilePath, { headers: { cookie: friendCookie } })).status, 404);
  assert.equal((await request(profilePath, { headers: { cookie } })).status, 200);
  const contacts = await request('/v1/me/friends', { headers: { authorization: 'Bearer ' + accessToken } });
  const [incoming] = (await contacts.json()).contacts;
  assert.equal((await relationshipAction(accessToken, friend.profile.profileId, 'accept', incoming.relationshipId)).status, 204);
  const forFriend = await request(profilePath, { headers: { cookie: friendCookie } });
  assert.equal(forFriend.status, 200);
  assert.match(forFriend.headers.get('cache-control'), /private|no-store/i);
  assert.ok((await forFriend.text()).includes('Игровое время'));
  assert.equal((await request(profilePath)).status, 404);
  assert.equal((await relationshipAction(accessToken, friend.profile.profileId, 'remove', incoming.relationshipId)).status, 204);
  assert.equal((await request(profilePath, { headers: { cookie: friendCookie } })).status, 404);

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

  const sessions = await (await request('/v1/auth/sessions', { headers: { authorization: 'Bearer ' + accessToken } })).json();
  const desktop = sessions.sessions.find(device => device.current);
  assert.ok(desktop && sessions.sessions.some(device => device.deviceName === 'Website'));
  const revokedDevice = await submit('/account', { sessionId: desktop.id }, loginCookie, desktop.id);
  assert.equal(revokedDevice.headers.get('location'), '/account?security=devices-updated');
  assert.equal((await request('/v1/me', { headers: { authorization: 'Bearer ' + accessToken } })).status, 401);
  assert.equal((await request('/account', { headers: { cookie: loginCookie } })).status, 200);
  const another = await request('/v1/auth/login', { method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ email, password }) });
  assert.equal(another.status, 200);
  const anotherToken = (await another.json()).accessToken;
  const allOthers = await submit('/account', {}, loginCookie, 'Выйти со всех остальных устройств');
  assert.equal(allOthers.headers.get('location'), '/account?security=devices-updated');
  assert.equal((await request('/v1/me', { headers: { authorization: 'Bearer ' + anotherToken } })).status, 401);
  const currentList = await (await request('/v1/auth/sessions', { headers: { authorization: 'Bearer ' + loginCookie.split('=')[1] } })).json();
  assert.equal(currentList.sessions.length, 1);
  const currentId = currentList.sessions[0].id;
  const closed = await submit('/account', { sessionId: currentId }, loginCookie, currentId);
  assert.equal(closed.headers.get('location'), '/login');
  assert.match(closed.headers.getSetCookie().join(';'), /Max-Age=0|Expires=Thu, 01 Jan 1970/i);
});

test('website exposes the four server metrics and the download and help pages', { skip: !origin }, async () => {
  const request = (path) => fetch(new URL(path, origin));
  const result = await request('/v1/platform-metrics');
  assert.equal(result.status, 200);
  const metrics = await result.json();
  const home = await request('/');
  assert.equal(home.status, 200);
  const html = await home.text();
  const count = new Intl.NumberFormat('ru-RU');
  const hours = new Intl.NumberFormat('ru-RU', { maximumFractionDigits: 2 });
  for (const [metric, expected] of [
    ['online', count.format(metrics.online)], ['accounts', count.format(metrics.accounts)],
    ['play-time', hours.format(metrics.playTimeMilliseconds / 3_600_000)], ['downloads', count.format(metrics.downloads)],
  ]) {
    assert.ok(html.includes('data-metric="' + metric + '">' + expected + '</dd>'));
  }
  assert.ok(html.includes(metrics.startedAt));
  for (const path of ['/download', '/support', '/privacy']) {
    assert.ok(html.includes('href="' + path + '"'));
    assert.equal((await request(path)).status, 200);
  }
  const download = await (await request('/download')).text();
  assert.ok(download.includes('Windows 11 x64'));
  assert.ok(download.includes('AppImage'));
  assert.ok(download.includes('https://github.com/DraimCiDo/CorpaGames/releases'));
  const policy = await (await request('/v1/retention-policy')).json();
  const privacy = (await (await request('/privacy')).text()).replace(/<!--.*?-->/g,'');
  assert.ok(privacy.includes(`сообщения хранятся ${policy.messageDays} дней`));
  assert.ok(privacy.includes('до удаления аккаунта'));

});
