# CorpaGames API

Requires Node.js 24 and PostgreSQL 17. Docker Compose can run the local database.
From this directory, install, test, and start the database:

```sh
npm ci
npm test
docker compose up -d --wait postgres
```

Apply migrations and start the API on Linux:

```sh
export DATABASE_URL=postgres://corpagames:local-development@127.0.0.1:5432/corpagames
npm run migrate
npm start
```

Start it in Windows PowerShell:

```powershell
$env:DATABASE_URL = 'postgres://corpagames:local-development@127.0.0.1:5432/corpagames'
npm run migrate
npm start
```

The API listens on `127.0.0.1:3000` by default. Override with `HOST` or `PORT`.
The Compose credentials are for local development. Set `DATABASE_URL` to the
credentials and endpoint for your own deployment outside this local stack.

| Endpoint | Behavior |
| --- | --- |
| `GET /health/live` | Reports that the HTTP process is responding |
| `GET /health/ready` | Returns HTTP 200 when PostgreSQL accepts queries and has the expected schema, HTTP 503 otherwise |
| `GET /v1/catalog/references/{namespace}/{externalId}` | Resolves a curated reference to the canonical game ID and title. Pass `editionKey` for a specific edition |
| `GET /v1/catalog/games/{gameId}` | Resolves a canonical UUID, including redirects from merged cards |
| `GET /openapi.json` | Serves the current HTTP contract |

Responses include `X-Request-Id` for lookup in the server logs.

## Curated game references

Run `npm run catalog:import -- mappings.json` after compiling and migrating the
server. The file is a JSON array of games with a stable UUID and the verified
references for each game. `editionKey` is optional and identifies a specific
edition when the source reference alone is ambiguous.

```json
[
  {
    "id": "f6212e50-8a3d-4c0c-afa2-17f7964b3b32",
    "title": "Example game",
    "references": [
      { "namespace": "steam", "externalId": "123" },
      { "namespace": "example-source", "externalId": "example-offer", "editionKey": "standard" }
    ]
  }
]
```

Keep the UUID when repeating an import. A reference already linked to a different
game rolls back the batch and requires a curator decision. After confirming that
two cards represent the same game, use `npm run catalog:merge -- SOURCE_ID TARGET_ID`.
Every source reference moves to the target, and old IDs continue to resolve to it.
Import future changes against the target ID.

For a desktop test build, set `CORPAGAMES_API_URL` before starting the launcher.
Use an HTTPS URL or loopback HTTP for local development. On launch the client
resolves the stored library record `id` in its `sourceId` namespace. The resolved
UUID is cached as `platformGameId`. The original `id`, `libraryId` and install
path remain the keys for local operations. An unavailable API leaves local
launching and the cached identity available.

## OIDC accounts and profiles

Configure all three values to enable the account routes and download intake:

| Variable | Value |
| --- | --- |
| `OIDC_ISSUER` | HTTPS issuer that supplies the desktop's access token |
| `OIDC_AUDIENCE` | This API's audience in the access token |
| `OIDC_JWKS_URL` | HTTPS URL of the issuer's signing keys |

Configurations using all three `DOWNLOADS_OIDC_*` variables still work. A complete
`OIDC_*` configuration supersedes the older names. The API accepts RS256 bearer
access tokens from the configured issuer and audience with `sub` and `exp`.

| Endpoint | Behavior |
| --- | --- |
| `PUT /v1/me` | Creates or returns the profile for the authenticated issuer and subject |
| `GET /v1/me` | Reads the authenticated account's profile |
| `PATCH /v1/me/profile` | Sets `displayName` (string or null) and/or `visibility` (`private`, `friends`, `public`) for the authenticated account |
| `GET /v1/profiles/{profileId}` | Reads only `profileId` and `displayName` when the profile is public |

The `/v1/me` routes require the `profile` scope. New profiles are private.
Renaming the profile or changing the identity provider's email claim preserves its
public UUID. The `friends` visibility is available as a preference and remains
hidden from the public endpoint until the friends service can check membership.
Profile responses are served with `Cache-Control: no-store` so an earlier public
response is not shared after a privacy change. Internal account IDs and provider
subjects are absent from the exposed profile JSON.

### Desktop sign-in

Register a public desktop client with the identity provider. Enable Authorization
Code with PKCE S256 and loopback redirects to `http://127.0.0.1:<port>/oauth/callback`
with an arbitrary local port. Configure the provider to include the API audience
and `profile` and `downloads:write` in the access token's scopes. Supply the
following environment variables before launching CorpaGames:

| Variable | Value |
| --- | --- |
| `CORPAGAMES_API_URL` | Platform API base URL |
| `CORPAGAMES_OIDC_CLIENT_ID` | Registered public desktop client ID |
| `CORPAGAMES_OIDC_AUTHORIZATION_URL` | Provider authorization endpoint |
| `CORPAGAMES_OIDC_TOKEN_URL` | Provider token endpoint |

Use HTTPS for remote endpoints. Plain HTTP is accepted only for numeric loopback
addresses for local tests. **Settings → Friends → CorpaGames account** opens the
system browser. Once the API confirms the profile, the launcher uploads completed
base-game download events. An interrupted or unacknowledged batch stays in SQLite
and is sent again with the same IDs. The access token stays in memory. Signing
out or closing the launcher ends the local session and keeps the local library
and pending download events.

## Download completion delivery

The desktop stores completed base-game downloads in `download-events.sqlite`
under its application data directory. Each row uses the existing download job UUID
and a UTC completion time. Update, add-on, cancelled and failed jobs are excluded.
The outbox keeps the completion UUID after acknowledgement so replaying a local
completion does not enqueue it again. The desktop keeps events locally until account sign-in succeeds. Only an HTTP
204 acknowledgement clears events from the pending batch.

`POST /v1/download-completions` uses the OIDC configuration above and requires
the `downloads:write` scope. The body contains `events`,
an array of 1–100 objects with `id` and `occurredAt`. A successful `204` confirms
the entire batch, including events received on a previous attempt. Retain the
original IDs on timeout or lost acknowledgement. The server stores completion IDs
and timestamps for aggregate counts. No issuer, token subjects, titles or local
paths are written into the completion table.

## PostgreSQL checks and backups

Set `TEST_DATABASE_URL` to a PostgreSQL test connection and run `npm test`.
The integration test creates and removes its own schema. Existing migrations
keep their original checksums. Add a new ordered migration for schema changes.

For a local test backup, stop writes and dump custom-format data from the Compose
service. Restore into a separate empty database before trusting the backup:

```sh
docker compose exec -T postgres pg_dump -U corpagames -Fc corpagames > corpagames-test.dump
docker compose exec -T postgres createdb -U corpagames corpagames_restore
docker compose exec -T postgres pg_restore -U corpagames -d corpagames_restore --exit-on-error < corpagames-test.dump
```
