# Full catalogs and source selection

CorpaGames indexes FreeTP, Online-Fix and Igruha separately, then groups matching games into a single showcase card. Source entry IDs, download URLs, installation handlers and installed-library records remain source-specific.

## Coverage

The checked-in snapshots were generated on 2026-12-03:

| Source | Indexed entries | Cached torrent offers |
| --- | ---: | ---: |
| FreeTP | 3,186 | 2,730 |
| Online-Fix | 2,069 | 802 |
| Igruha | 25,280 | resolved on demand |

The FreeTP + Online-Fix snapshots produce 3,653 showcase cards, including 1,503 games with offers from multiple sources. With Igruha the snapshots produce 26,701 cards and 2,484 games with multiple sources. Igruha includes announcements without downloadable releases. Counts describe the observed sources at generation time, not a permanent guarantee about site availability. These sources contain a few thousand games; Arachnel's separate Steam plugin supplies its much larger Steam-manifest catalog.

Online-Fix links without a cached torrent are resolved from the game's current public article when Install is pressed. Resolution runs on a tracked plugin worker and keeps the UI responsive. Failed resolution retains an existing cached offer or opens the source page if there is no usable torrent. It does not invent a magnet or bypass sign-in, CAPTCHA or hoster restrictions.

New FreeTP downloads may be behind a browser verification gate. Those entries remain in the catalog with an Open download page action. A gate page is never passed to the torrent client as if it were a torrent file.

## Updates

The native plugins return a snapshot immediately and start a detached incremental sync when due. All three sources refresh every six hours while the application is being used. The existing catalog remains available during refresh and offline. The host checks snapshot changes once per minute for plugins advertising `background_catalog`.

- Online-Fix: discover pagination from the index and visit every published index page, without the previous one-page cap. Public community magnets can seed matching entries; source articles remain the authority for fresh versions and links.
- FreeTP: refresh the maintained Hydra feed, compare it with the complete news sitemap, and retrieve missing or changed game articles. Unchanged articles are reused.
- Igruha: refresh every game sitemap, including image titles and covers. Article and torrent metadata are fetched on installation and when checking installed-game updates, using a short-lived cookie session for the public two-step download flow. There is no background crawl of all 25,280 articles. The newest full distribution is selected when its version/build can be compared with the other offers. Unknown or incomparable versions keep the page order; patch-only torrents are excluded. The selected torrent keeps its own version and installation kind. A missing download or a verification gate opens the game page instead.
- Requests are limited per host; HTTP 429 schedules the next request according to Retry-After. Authentication and challenge responses are recorded, not bypassed.
- Checkpoints, locking and atomic replacement let sync resume after interruption. Temporary failures retain the previous entries. Successful complete discovery can prune removed pages.
- Cached magnets with an explicit filename version that differs from the displayed version are excluded. This prevents a stale feed torrent from being labelled as a newer article build.

Refreshes need Python 3 and internet access; reading bundled snapshots does not. No system cron job or Codex automation is created.

For a manual refresh:

```sh
python3 sources/common/tools/catalog_sync.py --source freetp --output catalogs/freetp.json --force
python3 sources/common/tools/catalog_sync.py --source online-fix --output catalogs/online-fix.json --force
python3 sources/common/tools/catalog_sync.py --source igruha --output catalogs/igruha.json --force
```

A full article refresh can take time because request limits are respected. Local `.state.json`, `.status.json`, `.lock` and logs are not published. Only distributable snapshots are checked into Git.

## Identity and recommendation

Matching uses a Steam AppId where available, or a normalized full title with Unicode, punctuation and ampersand handling. Different known Steam AppIds do not merge. A title shared by multiple known AppIds does not assign an unknown-ID game arbitrarily to one of them. Edition words and numerals are retained; there is no fuzzy nearest-title match.

Within a group, source update timestamps take priority. Comparable numeric versions break timestamp ties, followed by direct or resolvable download availability and deterministic source/entry IDs. A newer browser-only offer stays recommended rather than being hidden behind an older automatic download. Unknown dates remain unknown. The first offer is selected by default; the user can choose another source. Version, update date and size are shown in the installation panel.

For the supplied Hela example, both sources describe version 1.2.0.28735. Online-Fix reports 2026-12-02 and FreeTP reports 2026-12-01, so Online-Fix is recommended. The FreeTP game page remains selectable even though its new download is browser-gated. Igruha Hela (article 17934) is the third offer, dated 2026-12-01, with repack version Build 27034156. Its RUNE release does not establish Online-Fix multiplayer support. Source selection chooses a distribution; it does not add a network fix to that distribution.

The optional `resolveDownload` virtual is appended to `ISourcePlugin`. Hosts only call it for plugins declaring `resolve_download`; existing plugin vtable slots and CatalogEntry layout are unchanged.

## Verification

Python tests cover full pagination beyond 100 pages, sitemap discovery, incremental cache reuse, transient failure retention, stale-version protection and browser-gated offers. Native tests cover cross-source grouping, the real Hela snapshots, source recommendation, conflicting AppIds, timezones, stable resolution IDs, Igruha portable installation without injected Steam overlay, three-source Hela grouping and a 65,000-entry merge. The benchmark runs on a worker in the application; the UI is not blocked by merging.

Source-page URLs and update dates stay attached to catalog rows after Steam metadata enrichment, including games without a cached magnet. An explicitly empty `--article` request fails instead of starting a full sync. Native resolution accepts only a successful one-entry response for the requested source page; it never substitutes the first row of a catalog snapshot.

## Game updates

Unknown versions remain empty, including across the plugin JSON boundary. Update checks use the installed source offer rather than another source's showcase version. Comparable semantic versions and build IDs are compared numerically; upload timestamps are a fallback for unknown versions. Older or identical known versions are not upgrades.

Manual checks and startup checks (when enabled) resolve links for installed games advertising resolve_download. Resolved offers remain available through in-session index refreshes until their source page changes. Update downloads use the same asynchronous source resolver as installation, create Update jobs, and record the selected payload's version/date for installation commit. An unchanged resolved release reports No updates.

Igruha ISO images are extracted with 7-Zip, then installed with the supported Inno Setup or portable handler. Unsupported installers produce a manual-install error. Installation happens in a sibling temporary directory; the current installation is replaced only after a game executable is found. Failed extraction or installation preserves the old installation.

For Minecraft Dungeons II, the observed Igruha page contains an older Build 25041023 repack and a newer Build 26808837 full ISO. The resolver selects the newer complete distribution rather than repeatedly fetching the old repack.
