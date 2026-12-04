# CorpaGames API

Requires Node.js 24 and PostgreSQL 17. Docker Compose can run the local database.
From this directory, install, test, and start the database:

```sh
npm ci
npm test
docker compose up -d --wait postgres
```

Start the API on Linux:

```sh
DATABASE_URL=postgres://corpagames:local-development@127.0.0.1:5432/corpagames npm start
```

Start it in Windows PowerShell:

```powershell
$env:DATABASE_URL = 'postgres://corpagames:local-development@127.0.0.1:5432/corpagames'
npm start
```

The API listens on `127.0.0.1:3000` by default. Override with `HOST` or `PORT`.
The Compose credentials are for local development. Set `DATABASE_URL` to the
credentials and endpoint for your own deployment outside this local stack.

| Endpoint | Behavior |
| --- | --- |
| `GET /health/live` | Reports that the HTTP process is responding |
| `GET /health/ready` | Returns HTTP 200 when PostgreSQL accepts a query, HTTP 503 when it is unavailable |
| `GET /openapi.json` | Serves the current HTTP contract |

Responses include `X-Request-Id` for lookup in the server logs.
