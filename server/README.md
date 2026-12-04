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
