import { createRemoteJWKSet, jwtVerify } from 'jose';
import type { JWTVerifyGetKey } from 'jose';
import type { DownloadAuthorization } from './download-events.js';

export function createDownloadAuthorizer(issuer: string, audience: string, keys: JWTVerifyGetKey) {
  return async (header: string | undefined): Promise<DownloadAuthorization> => {
    const token = /^Bearer ([^\s,]+)$/i.exec(header ?? '')?.[1];
    if (!token) return 'unauthenticated';
    try {
      const { payload } = await jwtVerify(token, keys, {
        issuer,
        audience,
        algorithms: ['RS256'],
        requiredClaims: ['sub', 'exp'],
      });
      if (!payload.sub?.trim()) return 'unauthenticated';
      if (typeof payload.scope !== 'string' || !payload.scope.split(/\s+/).includes('downloads:write')) {
        return 'forbidden';
      }
      return 'authorized';
    } catch {
      return 'unauthenticated';
    }
  };
}

export function configuredDownloadAuthorizer(env: NodeJS.ProcessEnv) {
  const { DOWNLOADS_OIDC_ISSUER: issuer, DOWNLOADS_OIDC_AUDIENCE: audience, DOWNLOADS_OIDC_JWKS_URL: jwksUrl } = env;
  if (!issuer && !audience && !jwksUrl) return undefined;
  if (!issuer || !audience || !jwksUrl) {
    throw new Error('Download event authorization requires DOWNLOADS_OIDC_ISSUER, DOWNLOADS_OIDC_AUDIENCE and DOWNLOADS_OIDC_JWKS_URL');
  }
  const jwks = new URL(jwksUrl);
  const issuerUrl = new URL(issuer);
  if ([issuerUrl, jwks].some((url) => url.protocol !== 'https:' || url.username || url.password || url.hash)) {
    throw new Error('Download event issuer and signing keys require HTTPS URLs');
  }
  return createDownloadAuthorizer(issuer, audience, createRemoteJWKSet(jwks));
}
