import { createRemoteJWKSet, jwtVerify } from 'jose';
import type { JWTVerifyGetKey } from 'jose';

export type AccountIdentity = { issuer: string; subject: string; scopes: string[] };
export type AccountAuthenticator = (authorization: string | undefined) => Promise<AccountIdentity | null>;

export function createOidcAuthenticator(issuer: string, audience: string, keys: JWTVerifyGetKey): AccountAuthenticator {
  return async (header) => {
    const token = /^Bearer ([^\s,]+)$/i.exec(header ?? '')?.[1];
    if (!token) return null;
    try {
      const { payload } = await jwtVerify(token, keys, {
        issuer,
        audience,
        algorithms: ['RS256'],
        requiredClaims: ['sub', 'exp'],
      });
      const subject = payload.sub;
      if (!subject?.trim() || subject.length > 255 || subject.includes('\0')) return null;
      const scopes = typeof payload.scope === 'string' ? payload.scope.trim().split(/\s+/) : [];
      return { issuer, subject, scopes };
    } catch {
      return null;
    }
  };
}

export function configuredOidcAuthenticator(env: NodeJS.ProcessEnv) {
  const platform = [env.OIDC_ISSUER, env.OIDC_AUDIENCE, env.OIDC_JWKS_URL];
  const legacy = [env.DOWNLOADS_OIDC_ISSUER, env.DOWNLOADS_OIDC_AUDIENCE, env.DOWNLOADS_OIDC_JWKS_URL];
  const [issuer, audience, jwksUrl] = platform.some(Boolean) ? platform : legacy;
  if (!issuer && !audience && !jwksUrl) return undefined;
  if (!issuer || !audience || !jwksUrl) {
    throw new Error('OIDC authorization requires a complete issuer, audience and JWKS URL configuration');
  }
  const jwks = new URL(jwksUrl);
  const issuerUrl = new URL(issuer);
  if ([issuerUrl, jwks].some((url) => url.protocol !== 'https:' || url.username || url.password || url.hash)) {
    throw new Error('The OIDC issuer and signing keys require HTTPS URLs');
  }
  return createOidcAuthenticator(issuer, audience, createRemoteJWKSet(jwks));
}
