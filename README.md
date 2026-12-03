# CorpaGames

A Linux / Steam Deck game launcher based on [Arachnel](https://github.com/BadKiko/Arachnel), with FreeTP and Online-Fix source plugins built from the same SDK as the application.

This is an initial implementation, not a verified multiplayer release. Catalog retrieval, native plugin loading, archive installation and runtime selection have automated checks. A successful process launch does not prove that multiplayer works; each game still needs a two-client lobby test on the target device.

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

## Online-Fix catalog

The plugin refreshes the first index page on demand and keeps a six-hour local cache. Only public torrent delivery is supported. Game pages without a public torrent, authentication challenges and failed requests are reported to stderr; a completely failed refresh preserves the previous catalog. No account credentials are collected.

For a larger catalog or a specific game, create a snapshot in the plugin bundle before building it:

```sh
python3 sources/onlinefix/tools/catalog.py --pages 10 --output sources/onlinefix/games-arachnel.json
python3 sources/onlinefix/tools/catalog.py --article 'https://online-fix.me/games/CATEGORY/GAME.html' --output sources/onlinefix/games-arachnel.json
```

The snapshot is used offline; a stale AppData cache takes priority. A scan supports up to 100 index pages. The first-page refresh is intentionally bounded; it does not represent the entire site. Catalog data is generated from live pages, never invented. Torrent info hashes are calculated from the original bencoded info bytes.

Downloads use the launcher's existing torrent queue. Portable archives are installed through 7-Zip with the site's archive password. Multi-part RAR and split 7z/ZIP start from the first volume. Installation stages files next to the destination and replaces an existing installation only after extraction and executable checks succeed. Separate `Fix Repair` directories are excluded from base-game archive selection. Standalone repair application and hoster/drive downloads are not implemented yet.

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
