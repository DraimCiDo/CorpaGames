import type { DownloadAuthorization } from './download-events.js';
import type { AccountAuthenticator } from './oidc.js';

export function createDownloadAuthorizer(authenticate: AccountAuthenticator) {
  return async (header: string | undefined): Promise<DownloadAuthorization> => {
    const identity = await authenticate(header);
    if (!identity) return 'unauthenticated';
    return identity.scopes.includes('downloads:write') ? 'authorized' : 'forbidden';
  };
}
