# CorpaGames API

For a production stack with the website, PostgreSQL and HTTPS, see the [self-hosting guide](../docs/SELF_HOSTING.md).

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
| `GET /v1/achievements/steam/{appId}?lang=english` | Returns Steam achievement metadata for a configured pilot AppID |
| `GET /v1/me/wallet?before={id}` | Returns the signed-in user's achievement balance and up to 25 ledger entries |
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

## Steam achievement catalog

Set `STEAM_WEB_API_KEY` on the API server and put the verified pilot AppIDs in
`STEAM_ACHIEVEMENT_APPS` as a comma-separated list. The launcher sends an AppID
and optionally `lang=russian` (the default is `english`). The API reads
`ISteamUserStats/GetSchemaForGame` over HTTPS. The key stays on the server.

The response status is `available`, `stale`, `not_supported`, or `unavailable`.
Available and stale responses include `updatedAt` and an `achievements` array
with Steam's external ID, localized name and description, and a hidden flag.
The API suppresses hidden names and descriptions. An empty array in an available
response means the game has no achievements. Successful responses are fresh for
six hours, and dated copies serve as a fallback for up to seven days. The desktop
client keeps its own copy per API origin, AppID, and language.

The response can also include a `rarity` map keyed by achievement ID. The
global percentage is fetched from Steam's public API without a key. Each
entry includes the percentage and its local point value
`max(1, ceil((100 - percent) / 10))`.

The desktop client reads local Goldberg/GSE progress. The authenticated route
`/v1/me/achievement-progress/steam/{appId}` lets a CorpaGames user share a
snapshot with accepted friends. Use `PUT` with an `unlockedIds` array to share
or update, `DELETE` to revoke, and `GET` to compare. Private profiles and
blocks suppress access. This feature tracks local score only.

## Verified achievement wallet

The personal account page displays the balance and its signed operations. The
API requires a bearer token with the `profile` scope and returns a decimal string
balance, newest-first entries, and a nullable `nextBefore` cursor. Send that cursor
as `before` to read older entries. Each page shows the current balance.

After building and migrating the API, use
`npm run wallet:manage -- <map|link|award|reverse> <trusted-input.json>` with
the server's `DATABASE_URL`. Each command reads a single JSON object.

| Command | Required JSON fields |
| --- | --- |
| `map` | `id` (stable achievement UUID), `gameId` (catalog UUID), `title`, and `references` with `provider`, `externalGameId`, and `externalAchievementId` for each verified equivalent |
| `link` | `profileId`, `provider`, and a verified provider `subject` |
| `award` | `provider`, `subject`, `externalGameId`, `externalAchievementId`, provider-unique `evidenceId`, UTC ISO 8601 `unlockedAt`, and numeric `rarityPercent` from 0 to 100 |
| `reverse` | `awardId` (decimal string), `operator`, and `reason` |

Use the management command only with operator-verified inputs or a trusted
game-server adapter. It assumes identity ownership, mappings and evidence
authenticity were established by the caller. A live provider adapter still
needs to be connected. Local progress sharing cannot write to the ledger.

Policy v1 awards 1–10 points using the rarity formula above and stores the
rarity and policy version with the entry. Only openings at or after the original
verified link timestamp qualify. Repeated evidence, or matching openings from
another mapped provider, cannot create a second award. Corrections append a
matching negative entry and keep the original award and evidence. The CLI
reports `awarded`, `already_recorded`, or `ineligible` for award inputs.

## Cloud save pilot

Set `CLOUD_SAVE_PROFILES_FILE` to a signed profile envelope file and
`CORPAGAMES_SAVE_PROFILE_PUBLIC_KEY` to its pinned Ed25519 public key in
unpadded base64url. `GET /v1/saves/profiles` serves the verified envelope
without authentication. Invalid signatures, unsupported document versions,
missing files and oversized catalogs return HTTP 503. The launcher independently
verifies the signature with its built-in key and retains a valid cached copy
when updates fail.

A signed `{"schemaVersion":1,"profiles":[]}` withdraws all save profiles.
The launcher persists that catalog and disables profile matching until a
valid catalog with applicable entries is published again. The `profiles`
field must always be an array.

Set `CLOUD_SAVE_S3_BUCKET` to enable the cloud save routes. Use a private
S3 bucket without object versioning or retention locks for this pilot. Grant the
API access to upload, read, and delete objects under `corpagames/saves/`.
Set `CLOUD_SAVE_S3_REGION` when needed. For an S3-compatible service, set
`CLOUD_SAVE_S3_ENDPOINT` to its origin. Set
`CLOUD_SAVE_S3_DOWNLOAD_ENDPOINT` to the client-facing HTTPS origin when it
differs. Both endpoints must serve the same bucket and preserve signed hosts,
paths and query parameters. `CLOUD_SAVE_S3_ACCESS_KEY` and
`CLOUD_SAVE_S3_SECRET_KEY` override the AWS SDK credential chain.

All routes below are relative to `/v1/me/saves/{catalogGameId}/{slot}` and
require an authenticated profile. A slot identifies one save format. Use a
different slot for incompatible editions or file layouts. Arbitrary paths sent
by the client never become server filesystem paths or object keys.

| Method and suffix | Behavior |
| --- | --- |
| `GET` | Returns `generation`, `head`, newest-first versions and quota. Both tokens start at `null`. |
| `PUT /versions/{revisionId}` | Upload with `generation`, `baseRevision`, `device`, and `files`. Each file contains a relative `path`, byte `size`, lowercase hexadecimal `sha256`, and standard base64 `data`. |
| `GET /versions/{revisionId}` | Returns metadata, the slot `generation`, an ordered `manifest` and a private, signed `downloadUrl` valid for 120 seconds. The object contains the raw bytes of each file concatenated in manifest order. |
| `PUT /restores/{revisionId}` | Publish an existing `sourceRevision` as a new head. Send `generation`, the current head in `baseRevision`, and `device`. |
| `DELETE /versions/{revisionId}` | Delete a noncurrent version. Pass `?generation={uuid}` after a clear. |
| `POST /clear` | Remove the slot's versions. Send `generation`, the current head in `baseRevision`, and a fresh UUID `requestId`. |

Use a unique UUID for each revision and resend the same UUID and body on retry.
For a file unchanged since `baseRevision`, omit `data` and send its path,
size and SHA-256. The server verifies ownership of that base, checks its object,
and reuses bytes only for an exact match of all three fields. Changed and new
files include their data. Each request lists the complete resulting manifest.
Files removed from that manifest are absent from the new version.
If the base is unavailable, the server returns `base_not_found` with HTTP 409.
Resend the same revision ID with all file data. Successful delta replays work
after removal of the base version. The retained object is a complete snapshot.

An upload from the current base publishes atomically. An upload from a stale
base returns HTTP 409 with `conflict_saved` and the saved revision. Both versions
are available for a manual restore. Restore and clear check the current head,
including on an empty slot. Clearing changes the generation so an old offline
upload cannot re-create the deleted saves. Clients must verify every downloaded
file's length and SHA-256 before applying a snapshot.

The pilot limits each snapshot to 256 files and 8 MiB of decoded data. It
allows 20 retained versions per slot and 128 versions or 128 MiB of live objects
per account, whichever limit is reached first. Quota errors return HTTP 413.
The metadata remains readable during an object-store outage. Failed uploads
preserve the previous head.

Schedule `npm run saves:cleanup` with the same database and S3 configuration.
It deletes up to 100 unreferenced objects per run and is safe to retry. Deletions
wait five minutes for previously issued download URLs to expire. Abandoned
uploads become eligible after one hour. Back up the database and bucket
together. Qt uses this API for manual backups, history and local restores when
an installation matches a signed profile.

## Native accounts and profiles

Set `CORPAGAMES_API_URL` before launching the desktop application. Use HTTPS for
public deployments. Loopback HTTP is supported for local development. In
**Settings → Friends → CorpaGames account**, users can sign in or register with
an email address and a password of 12–128 characters. An optional display name
appears on the public profile. Email addresses are case-insensitive and remain
private. Registration creates a public profile. Users can change profile
visibility through the authenticated profile API.

| Endpoint | Behavior |
| --- | --- |
| `POST /v1/auth/register` | Creates an account and returns its profile and a session token |
| `POST /v1/auth/login` | Verifies the password and returns a fresh session |
| `GET /v1/auth/email` | Reads the native account’s confirmation state and whether email delivery is configured |
| `POST /v1/auth/email/request` | Requests an email confirmation code for the signed-in account; returns 202 |
| `POST /v1/auth/email/confirm` | Consumes `{ code }` for this signed-in account; returns 204 |
| `POST /v1/auth/password-reset/request` | Takes `{ email }`; returns the same 202 response for known and unknown addresses |
| `POST /v1/auth/password-reset` | Consumes `{ code, password }`, changes the password and revokes every prior session; returns 204 |
| `GET /v1/auth/sessions` | Lists this account’s active sessions, opaque IDs, device names, timestamps and the current-session marker, without credentials |
| `DELETE /v1/auth/sessions/{sessionId}` | Revokes one of this account’s sessions. Repeating the request or using an ID from another account returns 204 without affecting it |
| `DELETE /v1/auth/sessions` | Revokes every other session and preserves the caller |
| `DELETE /v1/auth/session` | Revokes the supplied native bearer session |
| `GET /v1/me` | Reads the authenticated account's profile |
| `PATCH /v1/me/profile` | Sets `displayName` and/or `visibility` (`private`, `friends`, `public`) for the authenticated account |
| `GET /v1/profiles/{profileId}` | Reads a visible profile and any opted-in activity and play-time fields |

Passwords use salted scrypt. The server stores hashes of session tokens. Native
sessions expire after 24 hours, and the launcher keeps its token in memory.
Registration and login accept an optional `deviceName` of up to 80 characters.
The launcher supplies its operating system name and shows signed-in devices in
account settings. Activity timestamps update at most once per five minutes.
Revoking this device also clears the launcher session. Revoked devices lose API
access immediately and clear their session on their next authenticated request.
Signing out revokes the token when the API is reachable. Remaining sessions
expire server-side. Local game installations and unfinished download events
survive sign-out.

Profiles with `friends` visibility require a valid profile-scoped bearer token
for the owner or an accepted friend. Removing or blocking a friend ends that
access. Anonymous visitors and pending requests cannot read a friends-only
profile. Private profile pages return 404. Existing profiles keep their IDs
and visibility. Previously configured `OIDC_*` or `DOWNLOADS_OIDC_*` verifiers can
still serve existing integrations, including `PUT /v1/me` for a verified external
identity. Native registration always creates a separate account. Migration of an
external profile to native credentials is planned separately.

### Account export and deletion

`GET /v1/me/export` downloads `corpagames-<profileId>.jsonl` with
`application/x-ndjson`, `Content-Disposition: attachment` and `Cache-Control: no-store`.
The site exposes the download at `/account/export`; the launcher lets the user
choose a local file from account settings. It commits that file only after checking
the header, every JSON record and the final record count. A failed, interrupted or
cancelled export preserves any previous destination file.

The first line has `kind: "header"`, `format: "corpagames-account"`, `version: 1`,
`profileId` and `exportedAt`. Each data line has a dataset `kind` and a `data` object.
The last line has `kind: "end"` and the number of data records in `records`. Datasets
include profile and email settings, session metadata, play-time intervals, contacts,
blocks, authored messages and currently accessible friend conversations, read markers,
authored reports, contact-transfer metadata, achievements, provider links, wallet
history, cloud version metadata and the account's lobby data. Cloud file contents
remain available through the existing version download API. Download counters have
no account association. Password hashes and salts, session tokens and hashes, email
codes, transfer tokens and lobby invitation codes are excluded.

The API streams bounded cursor pages from one repeatable-read snapshot and permits
one export at a time per account on each API instance. Disconnecting cancels the
cursor and rolls back its read-only transaction. Other users' private data is not
included. This file contains private account data and is saved with owner permissions
where supported by the selected filesystem.

`DELETE /v1/me` takes `{ profileId, password }`. The supplied profile must match the
signed-in native account and the password must still be current when deletion commits.
The site and launcher require the user to type `DELETE` as an additional UI confirmation.
Wrong passwords return 403 without signing out, a mismatched account returns 409 and
successful deletion returns 204. Attempts are limited to six per IP per hour and two
concurrent password checks per API instance. External OIDC identities require their
own confirmation flow and return 409 from this native password flow.

Deletion atomically removes the account, credentials, sessions, friendships, messages,
reports, activity, achievements, wallet links/history, cloud version references and
lobby ownership/membership. Peers receive content-free refresh hints. All old devices
lose access, the website clears its cookie and the launcher clears its account state.
Local installations, game saves and independent download counters remain. The existing
cloud-object cleanup trigger schedules newly unreferenced objects for collection after
a five-minute grace period; continue running `npm run saves:cleanup` with the configured
S3 storage. A database failure rolls back the deletion. The short transaction serializes
lobby changes to keep admission and cascade deletion from acquiring locks in opposite order.

### Disconnect a verified game account

`GET /v1/me/providers` lists only the signed-in account's verified reward bindings as
`{ providers: [{ provider, subject, linkedAt }] }`. `DELETE /v1/me/providers/<provider>`
takes `{ profileId, password, subject }`, uses the same native password confirmation
as account deletion, and returns 204 when the own binding is removed or already absent.
It cannot remove another account's binding. Attempts are limited to six per IP per hour;
account deletion and disconnect share two concurrent password-check slots.

The site and launcher expose these bindings in account security/settings and require
`UNLINK` plus the current password. Disconnect stops new verified rewards from that
binding. Existing ledger entries, balance and local achievement progress stay unchanged.
Concurrent trusted linking, award recording and disconnect serialize through account
and binding locks. Only the trusted provider workflow can establish a binding again.
Local achievements do not depend on these reward-provider bindings. The current service
stores verified identities, not external OAuth access tokens; this operation removes
the CorpaGames binding and does not sign the player out of the external game service.

### Retention policy and maintenance

`GET /v1/retention-policy` publishes the configured policy without account data.
Set `ACCOUNT_MESSAGE_RETENTION_DAYS` to an integer from 1 to 3650; the default is 365.
Use the same value for the API and maintenance process. Deployment Compose forwards
it to both services. The website's privacy page reads this API value.

Ordinary direct messages expire after this period. Messages covered by an open
report stay available until review, and reported messages stay for the same period
after the decision. Resolved profile reports expire after that period from their
resolution; unresolved reports remain until review or account deletion. Expired
sessions, verification/reset codes, contact transfers and lobby leases are removed
on maintenance. Deleting a lobby also deletes its messages and invitations.

Profile data, play-time intervals, local achievements, verified reward links and
wallet history remain for the account's lifetime. Cloud versions remain within the
existing quota until deletion or account deletion. Version metadata remains until
account deletion to retain version identities and request deduplication. Cloud objects lose their references
immediately and become eligible for S3 collection after five minutes. Abandoned
uploads retain the existing one-hour grace period. Continue running `saves:cleanup`.
Download UUIDs/timestamps have no account association and remain for lifetime metrics
and deduplication until an explicit service reset.

From `server/`, inspect one bounded batch first:

```bash
npm run accounts:cleanup
```

Apply the same policy with:

```bash
npm run accounts:cleanup -- --apply --batch-size 500
```

The default is a read-only preview; only `--apply` deletes records. `--batch-size`
limits candidates per dataset to 1–1000 (default 500). JSON output contains aggregate
`candidates` and `deleted` counts, not identities, message text or tokens. Repeat if a
count reaches the batch limit. One advisory lock prevents overlapping collectors;
locked rows are skipped, moderation is checked again after row locks, and an error
rolls back the entire batch. Collection does not delete active accounts or their
play-time/achievement history.

Deployment provides an opt-in maintenance service. With the usual deployment
environment loaded, preview it using:

```bash
docker compose -f deploy/compose.yaml --profile maintenance run --rm account-maintenance
```

Then use `run --no-deps --rm account-maintenance --apply` in a scheduler, for example
every five minutes, after normal deployment and migration. Maintenance is not enabled
by the default Compose profile. Configure both account cleanup and S3 collection;
the API enforces expiry immediately while physical cleanup follows the job cadence.

### Account email delivery

Set both `ACCOUNT_EMAIL_API_KEY` (a Resend API key) and `ACCOUNT_EMAIL_FROM` (a
sender approved for your domain). Deployment Compose forwards these variables to
the API. With neither variable set, existing login continues to work, status
reports `deliveryConfigured: false` and code requests return 503. Partial
configuration is rejected at startup. The site exposes `/recover` and account
security forms; the launcher exposes confirmation and recovery in account settings.
Registration does not block existing functionality while email is unconfirmed.

Messages contain a code to paste into the site or launcher. Verification codes
expire after 30 minutes and require a session for the same account. Password
reset codes expire after 15 minutes. A successful reset also confirms the mailbox,
revokes all native sessions (including website sessions) and requires a new login.
The server stores only SHA-256 code hashes. Codes are one-use, are replaced on a
new request and never appear in an API response, redirect URL or application log.
Password recovery returns its generic acknowledgement before looking up the address
or contacting the provider, including when delivery fails. The in-process delivery
queue is bounded to four operations, returns 429 when full and drains on graceful shutdown. A process
crash may require another request. Do not add request-body logging to authentication endpoints.

Requests are limited to six per IP per hour for each request endpoint and one new
code per account and purpose per minute. Confirmation and reset attempts share the
existing password-operation limits. Failed mail delivery removes only that failed
code so a retry can request another. Production mail delivery requires a working
sender; automated tests inject a private test mailbox and never contact Resend.


## Play time

`POST /v1/me/play-time` accepts a JSON body with one to 64 `intervals`. Each interval
contains `sessionId`, `ordinal`, a catalog `gameId`, `startedAtMs` in UTC Unix
milliseconds, and `durationMs` from 1 to 20,000. The API returns HTTP 204 after
storing the batch for the authenticated account. Repeating the same session and
ordinal for that account leaves its original interval in place. The API rejects
a batch containing an unknown catalog ID with HTTP 422.

`GET /v1/me/play-time` returns the union of measured intervals as
`totalMilliseconds` and the duration in `games` for each canonical catalog game.
Merging catalog entries groups their previous intervals. Both routes require a
session with profile access. The launcher keeps its device history and retries
queued intervals after sign-in. Only intervals measured while using that account
and resolved against that server's catalog are uploaded. The website displays
the server total and per-game times in the owner's account.

## Launcher presence and public activity

The signed-in launcher calls `PUT /v1/me/launcher-presence` with
`{"gameId":null}` when idle or the resolved catalog UUID while the game process
is confirmed. It refreshes every 30 seconds. The API accepts native launcher
sessions and uses server time. Presence expires after 90 seconds without a
refresh and disappears when its session is revoked. With multiple live
sessions, the most recently reported playing session determines the game.

Owners can read and save `sharePlayTime` and `shareLauncherActivity` independently
using `GET` and `PUT /v1/me/activity-visibility`. Both default to false. The
profile page includes opted-in fields for viewers who can open the profile.
The shared play-time field contains the account total. Per-game totals are
available through the authenticated account endpoint.

## Profile details

`GET /v1/profiles/:profileId` returns the nickname and permanent profile ID.
Public profiles are readable anonymously; friends-only profiles require an accepted
friendship and a profile-scoped session. The owner can preview their own hidden
profile. An authenticated blocked viewer receives 404, including for public
profiles; public information remains visible anonymously.

When `sharePlayTime` is enabled, the response includes `playTimeMilliseconds` and
`games`: at most 20 recently played canonical games with `gameId`, `title`,
`milliseconds` and `lastPlayedAtMs` (UTC epoch milliseconds). Intersecting intervals
are counted once per game; overall time also removes overlaps between different
games. Merged catalogue entries are grouped together. Games are ordered by latest
recorded interval end, then ID. Disabling time sharing omits both fields. Current
launcher activity still uses the independent `shareLauncherActivity` setting.
All fields follow profile visibility; responses use no-store and Vary: Authorization.
Only recorded launcher intervals are included, not a platform library or imported hours.

The account page and launcher settings can change the nickname with the existing
owner-only `PATCH /v1/me/profile`. Changing the name preserves the ID, profile link,
friendships and recorded time. No additional database migration is needed for these
profile details.

## Profile appearance

Migration 028 creates `profile_customizations`. Run `npm run migrate` before starting
the updated API. The data and processed images live in PostgreSQL and are included
in database backups, account export and cascading account deletion. No separate
image host or storage credentials are needed.

`GET /v1/me/profile-customization` reads the authenticated owner's settings.
`PUT` replaces `summary` (plain text, up to 500 characters), `theme`
(`midnight`, `emerald`, `violet`, `ember`), `favoriteGenres` (up to six distinct
IDs from the API schema) and `showFriends`. Favorite genres are user-selected
interests. They are not inferred from hours or asserted as verified statistics.

Optional `avatarUpload` and `coverUpload` accept raw base64 PNG/JPEG/WebP files up
to 2 MiB each. Omit the field to retain its current image; send null to remove it.
The server checks the file format and decoding, limits decoded input to 12 million
pixels, strips metadata, crops/resizes to 256×256 and 1280×320, and stores JPEG.
SVG and animated output are not supported. Two image operations run concurrently;
updates are limited to 20 per minute per IP. The request body limit is 6 MiB.
When proxying the service, permit requests of this size. The website server action
has the same limit. Each processed image is at most 256 KiB.

Readable profiles include optional `customization` with processed image data URLs,
`memberSince`, and the authenticated viewer's `relationship`. `social` is returned
only when the owner enables `showFriends`: it contains the accepted friend count
and up to 12 public friend profiles. Private/friends-only peers and blocked peers
are excluded from that list. A public count does not expose their identities.
Appearance follows the profile's public/friends/private visibility; hours/history
and activity retain their independent sharing settings. All responses are no-store.
The launcher and website can edit appearance, follow friends and send/accept requests
from the profile. No profile comments or user-generated scripts are executed.

## Account friends

The launcher uses the authenticated `GET /v1/me/friends` list for accepted
friends, incoming and outgoing requests, and profiles blocked by the owner.
`GET /v1/me/friends/:profileId` finds a public profile by exact UUID.
`GET /v1/me/friends/search?q=<nickname>` searches public display names by prefix,
without case sensitivity. The query is trimmed and NFC-normalized and must contain
2–64 characters. `%`, `_` and backslash are literal characters. The response is
`{ profiles: [{ profileId, displayName }], truncated }`, with at most 20 profiles;
exact names come first, followed by name and stable profile ID order. Names are
not unique: select the intended profile by its ID before sending a request.
The owner, private/friends-only profiles and either direction of blocking are
excluded. Results use `Cache-Control: no-store`; this route allows 30 requests per
minute per IP. Enter a longer prefix when `truncated` is true. Migration 027 adds
a partial name index; run the normal `npm run migrate` step during deployment.

`POST /v1/me/friends/:profileId` accepts `request`, `accept`, `remove`,
`block`, or `unblock` in the `action` field. Acceptance and removal require
the current `relationshipId` from the list. An incoming request must be
accepted by its recipient. Crossing requests keep one pending row. Removing
a request and replaying its old ID leaves a later request intact. Blocking
clears the relationship and prevents new requests in both directions until
all blocks in the pair are cleared. The list omits activity from profiles
that have not made it public.

## Download completion delivery

The desktop stores completed base-game downloads in `download-events.sqlite`
under its application data directory. Each row uses the existing download job UUID
and a UTC completion time. Update, add-on, cancelled and failed jobs are excluded.
The outbox keeps the completion UUID after acknowledgement so replaying a local
completion does not enqueue it again. The desktop keeps events locally until account sign-in succeeds. Only an HTTP
204 acknowledgement clears events from the pending batch.

`POST /v1/download-completions` accepts native sessions or a configured OIDC token with the `downloads:write` scope. The body contains `events`,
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

## Direct messages

The authenticated routes below use the peer's public profile UUID. Both
participants must have an accepted friendship, and either participant's block
denies access. History and read markers are retained when a friendship ends
and become available again if both participants establish a new friendship.

| Route | Behavior |
| --- | --- |
| `GET /v1/me/friends/:profileId/messages` | Returns the latest page by default. Use `before` with the oldest loaded ID for older history, or `after` with the latest known ID to catch up. Results are ordered oldest first. `limit` defaults to 50 and may be up to 100. Continue in the same direction while `hasMore` is true. |
| `POST /v1/me/friends/:profileId/messages` | Takes `{ clientId, body }` with a client-generated UUID and up to 2,000 characters of text. Returns 201 for a new message or 200 for a retry with the same recipient and trimmed text. Reusing an ID for a different message returns 409. Each sender can create 30 messages per minute across conversations. |
| `PUT /v1/me/friends/:profileId/messages/read` | Takes `{ through }` with a message ID from the conversation. Returns 204 and advances the account's read marker only if the supplied ID is newer. |

Message IDs and read markers are decimal strings. The initial read marker and
catch-up cursor are both `"0"`. A history response includes `lastReadId` and
the account's total `unread` count for the conversation across all pages.

Signed-in launcher clients can subscribe to `GET /v1/me/chat-notifications`
with a WebSocket upgrade and the same bearer token. A `{"type":"chat_changed"}`
frame prompts clients to refresh the friends list and catch up over HTTP with
their existing cursor. The friends list includes `unreadMessages` per contact.
Clients also refresh on connection and periodically, covering missed events
and changes handled by another API instance. The socket accepts no application
commands. Session validity is checked before notifications and on heartbeat.

### Chat moderation

A recipient can report an incoming message in the launcher or call
`POST /v1/me/chat-reports/:messageId` with a JSON object containing reason
(harassment, spam, or other). Reports are accepted after blocking or removing
the sender. Each recipient can submit 10 new reports per 24 hours. Repeating
a report preserves the original reason and returns the same 204 response.

Run the moderation commands from a trusted deployment shell with the API
database connection configured. With Compose, prefix each command with
`docker compose exec api`.

    npm run chat:moderate -- list
    npm run chat:moderate -- show 123
    npm run chat:moderate -- dismiss 123 operator-name
    npm run chat:moderate -- suspend 123 operator-name 7

The queue shows up to 100 pending reports. The show command displays the
reported message for review. Keep that output in the restricted operator
session. Decisions record the operator and time. A suspension lasts 1–30 days
and prevents new messages across all conversations. The sender retains access
to chat history and can retry a previously accepted submission. Overlapping
suspensions preserve the latest expiry.

### Profile reports

The launcher can report an account found in profile search or visible in its
contacts. An account can also report a profile it has blocked. Send a reason
and a client UUID to POST /v1/me/profile-reports/:profileId. The API deduplicates
retries and accepts one open complaint per reporter and target. The limit of
10 new reports per 24 hours covers profiles and chat messages together.

    npm run chat:moderate -- list-profile
    npm run chat:moderate -- show-profile <report-uuid>
    npm run chat:moderate -- dismiss-profile <report-uuid> <operator>
    npm run chat:moderate -- suspend-profile <report-uuid> <operator> 7

The review record includes the reported display name as it appeared when the
complaint was filed. Suspension applies the same chat sending restriction as
a message report.

### Transfer a saved contact

Both people sign in and open **Contacts by code**. One selects **Transfer**
beside the other person's saved entry and privately shares the generated code
through a channel they already use with that contact. The receiver opens
**Transfer** beside the reciprocal saved entry, pastes the code, and confirms.
The accepted friendship appears on the account friends list on both devices.

The server checks the two saved public fingerprints in opposite directions and
requires a valid authenticated session at both steps. Legacy six-digit relay
codes cannot prove account ownership. The new code expires after 15 minutes.
Generating another replaces the previous one. Redemption checks both block
directions, consumes the code atomically, and cannot restore a friendship
that was later removed. The local contact records stay available during
migration. If either saved record is missing or cannot be matched, send a
new account friend request by profile ID or profile link.

## Game lobbies

The compatibility registry is available to signed-in clients at `GET /v1/lobbies/compatibility?gameId=<id>`. Import checked records with `npm run lobbies:compatibility -- records.json` after configuring the game's modes. Records are upserted by game, mode, edition, store, platform, build and runtime. A failed record rolls back the batch. Removing a mode also removes its compatibility records.

```json
[
  {
    "gameId": "2b368c00-5153-4f71-8a21-c8a59029ca30",
    "mode": "online_coop",
    "edition": "Standard",
    "store": "steam",
    "platform": "windows",
    "build": "1.0",
    "runtime": "native",
    "status": "pending",
    "instructions": "",
    "evidenceUrl": "https://example.test/publisher/multiplayer"
  }
]
```

Replace the example with the publisher's reference and actual installation details. Platforms are `windows`, `linux` and `steamdeck`. Stores are `steam`, `epic`, `xbox` and `standalone`. Status is `pending`, `manual` or `incompatible`. A `manual` record requires instructions and a past UTC `testedAt` timestamp. Optional `crossplayGroup` identifies editions whose crossplay was checked together. The registry describes a tested setup and does not execute launch commands.

A record may include up to 20 `installations`, each containing `sourceId`, `entryId`,
`version`, `file` and lowercase `sha256`. These identify a tested source offer and a
file relative to its installation root. Absolute paths, traversal and Windows drive
paths are rejected. Publish the exact installed version; an explicit empty `version` matches only
an installation whose version is also unknown, with SHA-256 still mandatory.
This allows fingerprinted local imports and unversioned catalog offers without a
version wildcard. Imported Steam games use
the non-empty `buildid` in their current app manifest; a missing Steam manifest never matches. For example:

```json
"installations": [
  { "sourceId": "igruha", "entryId": "source-entry-id", "version": "1.0",
    "file": "bin/game.exe", "sha256": "replace-with-64-lowercase-hex-digits" }
]
```

The launcher checks the installed source, version, OS, runtime and SHA-256 on a worker.
It repeats this check before launching a `manual` setup from an active lobby. The
normal launch workflow retains cloud-save checks and runtime preparation. Use
`native` for native executables, `steam` for imported Steam games, or the exact
selected Proton display name for Windows executables on Linux. A missing mapping
never counts as verified. This verifies a build against the operator's test record;
it does not establish that a remote multiplayer server is reachable.

For a tested Steam Lobby invitation flow, set `adapter: "steam_lobby"`, `steamAppId`
to the real Steam AppID, `store: "steam"` and `runtime: "steam"`. Each installation
must use `sourceId: "steam-import"` and `entryId: "steam-import-<AppID>"`. Only
online multiplayer/co-op modes support this adapter. Keep the setup pending until
a two-device game test establishes the flow; publishing a manual record still
requires its test date and instructions.

The room owner can `PUT /v1/lobbies/<id>/connection` with
`{"invitation":"steam://joinlobby/<AppID>/<LobbyID>/<SteamID>"}`. An empty string
removes it. The API accepts only bounded numeric IDs and requires the AppID to be
registered as the canonical game's `steam` reference. Only room members receive
`steamInvitation` in the room response; discovery never contains it. Participants
cannot replace it. The client also checks the AppID and verified imported build
before handing the join URI to Steam. Steam handles login, ownership and the actual
session admission. CorpaGames does not create a Steam Lobby or verify that the
owner-supplied lobby still exists. Other Steam protocols and arbitrary launch
commands are not accepted by this endpoint.

Before launch, the owner selects a tested setup with
`PUT /v1/lobbies/<id>/setup` and the five registry keys `edition`, `store`,
`platform`, `build`, `runtime`. The API resolves these against the room's canonical
game and mode and accepts only a current `manual` record. Selection resets member
readiness and removes the previous Steam invitation. The members-only room response
includes the current selected `setup`; it becomes null if the operator removes or
revokes its test record. Clients accept the same keys or an explicitly shared,
non-empty `crossplayGroup` in the same game mode. The compatibility registry is fetched again before each launch, so a cached peer
record cannot bypass revocation. Installed files are checked again, then the room
is re-read before dispatch. Steam joins use the normal launch path,
including any configured CorpaGames cloud-save check and the original join target
after the user resolves a save conflict.

After verifying the publisher's supported modes, save a JSON file with canonical game IDs and run `npm run lobbies:import -- modes.json` from the server directory with `DATABASE_URL` configured.

```json
[
  {
    "gameId": "2b368c00-5153-4f71-8a21-c8a59029ca30",
    "modes": ["online_coop", "lan"]
  }
]
```

The command replaces the modes for each listed game in one transaction. Games omitted from the file retain their configuration. An empty `modes` array disables rooms for that game. Removing a mode closes its existing rooms and removes their invitations and messages through database foreign keys. Duplicate game IDs, unsupported modes, missing games and merged IDs reject the entire batch. Use the canonical IDs from your imported catalog. The UUID above is an example.

Migration `029-lobby-declarations.sql` adds publisher-declared multiplayer facts, separately from tested build compatibility. Apply migrations with `npm run migrate` before starting the new API. The optional `declarations` array in each mode import records up to 64 edition/store/platform declarations:

```json
[
  {
    "gameId": "2b368c00-5153-4f71-8a21-c8a59029ca30",
    "modes": ["online_coop", "lan"],
    "declarations": [
      {
        "mode": "online_coop",
        "edition": "Standard",
        "store": "steam",
        "platform": "windows",
        "publisher": "Example publisher",
        "crossplay": "Steam and Epic on Windows",
        "evidenceUrl": "https://example.test/publisher/features",
        "recordedAt": "2026-01-01T00:00:00Z"
      }
    ]
  }
]
```

Replace the example with the publisher's documented facts and the time you recorded the source. `mode` must be included in `modes`. Store values are `steam`, `epic`, `xbox`, `standalone`; platforms are `windows`, `linux`, `steamdeck`. `publisher`, `edition`, HTTPS `evidenceUrl` without credentials and a non-future UTC `recordedAt` are required. Optional `crossplay` is a bounded human-readable publisher statement, not a tested `crossplayGroup`. No `status`, adapter or installation fingerprint is accepted in a declaration.

An explicit `declarations` array replaces the publisher facts for that game atomically with its modes; `[]` clears only those facts. Omitting it preserves facts for retained modes, so existing import files remain compatible. Removing a mode cascades to its facts as well as its rooms and tested configurations. Invalid declarations, duplicate edition/store/platform/mode combinations or a failed game update roll back the entire import. Facts on a merged game are not automatically treated as evidence for another canonical game; review and re-import them for the target ID.

`GET /v1/lobbies/compatibility?gameId=<id>` returns `{ entries, declarations }`. `entries` remains the tested compatibility registry; declarations do not enable a launch or establish interoperability. Existing clients can ignore the additional field. Rooms can gather players for a declared mode while connection verification is pending.

Migration `017-lobbies.sql` adds a catalog allowlist in `catalog_lobby_modes` and stores lobby membership in PostgreSQL. Record a mode for the canonical game ID only after checking the publisher's supported modes. The allowed values are `online_multiplayer`, `online_coop`, `lan`, and `local_coop`. A catalog entry without a configured mode cannot host a lobby.

All routes require an account token with the `profile` scope.

| Route | Behavior |
| --- | --- |
| `GET /v1/lobbies/modes?gameId=<id>` | List the configured modes for the game. |
| `GET /v1/lobbies?gameId=<id>` | Find active public rooms for the game. |
| `GET /v1/me/lobbies` | Find active public and private rooms the account joined. |
| `POST /v1/lobbies` | Create one room per owner with `gameId`, `mode`, `visibility` and `capacity` from 2 to 16. An identical retry returns the existing ID. |
| `GET /v1/lobbies/<id>` | Read the roster and readiness as a member. Display names follow profile visibility. |
| `POST /v1/lobbies/<id>/invitations` | As the owner of a private room, generate a code valid for 10 minutes while the room is active. Issuing a new code replaces the old one. |
| `POST /v1/lobbies/<id>/friend-invitations` | As the owner, send a personal invitation to a current friend with `{ "recipientId": "..." }`. An identical retry keeps the current invitation and expiry. |
| `GET /v1/me/lobby-invitations` | Read your active incoming invitations. |
| `PUT /v1/me/lobby-invitations/<id>` | Accept an incoming invitation. Returns the room ID if a place is available. |
| `DELETE /v1/me/lobby-invitations/<id>` | Decline an incoming invitation. |
| `PUT /v1/lobbies/<id>/members/me` | Join a public room with an empty JSON object or a private room with `{ "code": "..." }`. A full room returns HTTP 409. |
| `PATCH /v1/lobbies/<id>/members/me` | Set readiness with `{ "ready": true }` or `false`. |
| `DELETE /v1/lobbies/<id>/members/me` | Leave as a member or close as the owner. |
| `POST /v1/lobbies/<id>/messages` | Members send `{ clientId, body }` with a UUID and 1–2,000 characters. An identical retry returns 200, a new message 201, conflicting reuse 409. Sending is limited to 30 messages per sender per minute across rooms and honors account chat suspensions. |
| `PUT /v1/lobbies/<id>/heartbeat` | As the owner, extend the room lease to 90 seconds from the request. |

Share a private invitation as the room ID plus its code. The API stores only the code's SHA-256 hash. Send the owner's heartbeat about every 30 seconds. Once the lease expires, the room disappears and the owner can create a new room. Blocking an account hides rooms shared with that account and prevents joining rooms that contain it. Membership explicitly allows another participant to block the account even when the profile is private.

In the launcher, open the lobby dialog from a game card to find or create a room. The owner can invite a friend from the room and the recipient can accept or decline in Game lobbies under Friends. Migration `018-lobby-invitations.sql` stores personal invitations for up to 10 minutes while the room is active. Access is checked again on acceptance, including friendship, blocks and room capacity. The notification socket sends `lobby_invitations_changed` so clients can refresh their inbox over HTTPS. Incoming invitations remain available after reconnecting.

The owner app keeps renewing its room while signed in even when the dialog is closed. Room reads include the latest 100 messages in chronological order. Messages belong to the room and are deleted when it is deleted. Blocked senders are hidden, and nonmembers cannot read or send messages. The notification socket sends the content-free `lobbies_changed` hint for membership, readiness, chat and owner closure. Clients fetch the authorized room state over HTTPS and retain a six-second polling fallback. Reconnecting refreshes the room. Game connection adapters are tracked in CG-07.

## Public platform metrics

GET /v1/platform-metrics returns four totals and UTC collection and snapshot
timestamps. The server caches one snapshot for 15 seconds. Active launcher
accounts have a valid session and a heartbeat from the last 90 seconds.
Multiple devices of the same account count once. The account count includes
existing native and provisioned accounts. Total play time sums the union of
measured intervals for each account across games and devices.

Game downloads count completed full transfers recorded by the launcher.
HTTP, torrents and plugin-owned transfers share the job UUID as the event
key. The launcher can recover a confirmed transfer from persisted job data
and retry after sign-in. Updates, add-ons, imports, failures and unfinished
transfers do not create an event. Already accepted historical events remain
part of the count. Older local job records without confirmation remain in
local history. The endpoint exposes only the totals and timestamps.
