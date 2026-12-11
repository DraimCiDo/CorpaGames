import assert from 'node:assert/strict';
import { test } from 'node:test';
import { steamLobbyInvitation } from '../dist/steam-lobby.js';

test('Steam lobby invitations accept only bounded numeric join targets', () => {
  const url = 'steam://joinlobby/730/109775241012345678/76561198012345678';
  assert.deepEqual(steamLobbyInvitation(url), { appId: '730', url });
  for (const value of [url + '\n', url + '?run=evil', url + '/extra',
    'https://example.test', 'steam://run/730', 'steam://joinlobby/0/1/1',
    'steam://joinlobby/4294967296/1/1', 'steam://joinlobby/730/18446744073709551616/1'])
    assert.equal(steamLobbyInvitation(value), null);
});
