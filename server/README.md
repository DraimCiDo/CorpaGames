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
| `GET /openapi.json` | Serves the current HTTP contract |

Responses include `X-Request-Id` for lookup in the server logs.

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
