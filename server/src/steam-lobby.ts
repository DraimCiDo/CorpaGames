export function steamLobbyInvitation(value: string) {
  const match = /^steam:\/\/joinlobby\/([1-9][0-9]{0,9})\/([1-9][0-9]{0,19})\/([1-9][0-9]{0,19})$/.exec(value);
  if (!match || match[0] !== value || BigInt(match[1]) > 4294967295n
    || BigInt(match[2]) > 18446744073709551615n || BigInt(match[3]) > 18446744073709551615n) return null;
  return { appId: match[1], url: value };
}
