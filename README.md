# CorpaGames

A Linux / Steam Deck game launcher based on [Arachnel](https://github.com/BadKiko/Arachnel), with FreeTP, Online-Fix and Igruha source plugins built from the same SDK as the application.

This is an initial implementation, not a verified multiplayer release. Full catalog indexing, matching, source selection, native plugin loading, archive installation and runtime selection have automated checks. A successful process launch does not prove that multiplayer works; each game still needs a two-client lobby test on the target device.

[Self-hosting the CorpaGames website and platform API](docs/SELF_HOSTING.md) (Russian)

[Testing the platform, achievements and cloud saves](docs/TESTING_PLATFORM.md) (Russian)

## Linux AppImage

Download the x86_64 AppImage from [GitHub Releases](https://github.com/DraimCiDo/CorpaGames/releases), allow it to run as an executable, and launch it. Qt, Python, archive tools, and all three source plugins are bundled. The host needs glibc 2.35+ and working graphics drivers; native Steam is required for Steam-based features.

See [Linux and Steam Deck instructions](docs/LINUX_APPIMAGE.md), including a FUSE-free extraction mode. Steam Deck hardware hasn't been physically tested. The older 0.1.0 CachyOS archive requires system Qt and is kept as a historical release.

## Build and run

Requirements: C++20 compiler, CMake 3.20+, Qt 6.8+ development packages (including Quick, QML, ShaderTools, Multimedia, Concurrent, DBus and private Quick headers), libtorrent-rasterbar and Boost headers, Python 3, 7-Zip, unzip and native Steam. QmlMaterial is fetched at the pinned upstream revision. Its icon fonts require Git LFS.

```sh
git clone https://github.com/DraimCiDo/CorpaGames.git
cd CorpaGames
git lfs install
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target arachnel_app -j4
./build/arachnel_app
```

Both source plugins are copied to `build/plugins/` and discovered automatically. Application data uses the CorpaGames identity. Existing Arachnel settings are not automatically migrated. Internal C++ namespaces, the QML module name and binary name remain compatible with Arachnel.

For an already built host, build just the Online-Fix plugin:

```sh
cmake -S sources/onlinefix -B build-onlinefix -DCMAKE_BUILD_TYPE=Release
cmake --build build-onlinefix -j4
```

Install `build-onlinefix/dist/online-fix.arach` through Settings → Plugins → Install from file. Use a host built from the same SDK checkout and Qt toolchain; this package is not a universal binary for arbitrary distributions.

## Full catalogs and automatic updates

The plugins bundle full source snapshots: 3,186 FreeTP entries, 2,069 Online-Fix entries and 25,280 Igruha sitemap entries. Igruha includes announcement pages, so its indexed count is not a count of downloadable releases. Updates run incrementally in the background every six hours. Old data stays available during refresh and offline; changed snapshots appear without restarting the app.

Matching games appear as one card with a source count. The installation panel lets you switch sources and shows version, update date and size. The most recently updated source is selected by default; version and automatic download availability break ties. The chosen source keeps its own download and installation pipeline.

Online-Fix resolves current public torrent links when Install is pressed, including games without a cached magnet. Igruha resolves the newest comparable full distribution through the source download page and handles repacks, portable folders and ISO images. Installed-game update checks resolve the source before downloading. FreeTP links requiring browser verification have an Open download page action. Browser sign-in, CAPTCHA and hoster-only downloads are not automated.

See [coverage, update behavior and matching rules](docs/FULL_CATALOGS.md). The larger Steam catalog from Arachnel is a separate source, not part of these sites.

## Proton and multiplayer

The existing Arachnel launch pipeline supplies Online-Fix DLL overrides, Steam integration and per-game Proton prefixes. The optional Steam runtime wrapper now follows `require_tool_appid` in Proton's `toolmanifest.vdf`, with a GE-Proton version fallback. GE-Proton 11 selects Runtime 4; GE-Proton 8–10 selects Sniper; older GE selects Soldier. A missing required runtime does not silently select a different generation.

Microsoft Store Online-Fix configurations are preserved and do not receive Steam AppIds or Valve overlay preload. The plugin reads `MicrosoftGame.config` to select the declared executable instead of an unrelated EXE found in the same folder. This handling does not establish Microsoft Store game compatibility under Proton.

Games marked as containing an online fix are not automatically relaunched with that fix disabled after an early exit.

[Implementation comparison with onlinefix-linux](docs/ONLINEFIX_COMPARISON.md) · [Verification and remaining work](docs/CORPAGAMES_STATUS.md) · [Source provenance](THIRD_PARTY.md)

## Checks

```sh
python3 -m unittest discover -s tests -v
ctest --test-dir build-onlinefix --output-on-failure
```

Runtime dependency preparation runs on a worker so installers cannot block the UI heartbeat. Installed games can be launched by library ID with `./build/arachnel_app --launch-game GAME_ID`.

The native smoke check loads the actual plugin library and verifies its source interface. Runtime selection tests cover manifest precedence, GE generations and ARM64. Python tests cover torrent hashes, page encodings, public link filtering, multipart selection, unsafe archive entries, encrypted extraction, rollback on failure and separation of download/install directories.

Library cards have a right-click menu for launch, settings, updates, source reinstallation, game folders, shortcuts, Steam entries, and removal. Source changes require confirmation and install the chosen release; they do not relabel an existing build.

Catalog sorting includes Steam recommendation counts, Metacritic scores, release dates, and sources. Size ranges, co-op, and explicit unknown metadata filters are available alongside genre, source, installation type, recency, and add-on filters. Metadata describes the game, not verified online compatibility.

Friends provides relay-based presence, friend codes, and game suggestions. Suggestions open a game card; they do not join a game session or supply a multiplayer implementation.

The catalog toolbar has quick filters for online-fix availability, single-player, multiplayer, co-op, and genres. Online-fix availability includes alternative source offers without changing which release the card recommends.
