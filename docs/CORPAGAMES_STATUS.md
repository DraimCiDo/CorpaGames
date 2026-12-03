# Verification status

Implemented:

- Arachnel application base with a separate CorpaGames settings identity and fork-specific update/crash-report URLs.
- FreeTP plugin vendored and built against the application's SDK.
- Igruha API v4 native plugin with a 25,280-entry sitemap snapshot, six-hour updates, on-demand public torrent resolution and shared repack/portable installation.
- Online-Fix API v4 native plugin with a full source index, lazy public torrent resolution, incremental background refresh and offline snapshots.
- Complete FreeTP sitemap reconciliation, conservative cross-source grouping, source selection and freshness recommendations. See FULL_CATALOGS.md.
- Password-protected portable installation with first-volume selection, path/link validation, staging and replacement rollback.
- Proton Steam runtime selection using toolmanifest.vdf and GE version fallback, including Runtime 4.
- Early-exit handling preserves the online-fix setting for BundledFix games.
- Steam OnlineFix.ini updates preserve other sections, hashes and DLC configuration, and create a backup before writing.
- Microsoft Store / WinGDK configs are left unchanged and are not given Steam AppIds or Valve overlay preload. MicrosoftGame.config supplies the executable selection.
- Runtime setup runs on a worker with worker-local settings, Proton manager and network service; progress returns through queued GUI signals. Launches are serialized while preparation is active.

Verified locally:

- Full application builds on CachyOS with Qt 6.12.1 and loads both native plugins with matching API v4 / CatalogEntry layout.
- The QML interface starts; FreeTP loaded 2,863 catalog entries in the startup probe.
- Catalog sync and multi-source regression checks extend the original Python and native checks; see FULL_CATALOGS.md.
- Public metadata retrieval for PC Store Together produced a real magnet, title and version 1.2.2. A first-page live scan produced 41 downloadable entries and skipped 3 pages with missing public torrents or an HTTP 401 response.

Local game test on CachyOS:

- No Asteroids (FreeTP) entered runtime preparation in an isolated prefix. The inherited synchronous installer path triggered the UI hang watchdog; runtime preparation has now been moved off the GUI thread.
- A direct Proton dependency-installer probe failed with X_GLXCreateContext / BadValue. The same machine's glxinfo fails and vulkaninfo reports no valid GPU. nvidia-smi reports Driver/library version mismatch; loaded kernel module 620.73.04 versus NVML library 620.85. The user confirmed the system had not been rebooted after the driver update.
- Minecraft Dungeons II is a Microsoft Store / WinGDK build, not a Steam fix. Its config and manifest revealed the need for the preservation and executable-selection fixes above. The game itself has not been launched.
- Game configuration backups were saved locally before the tests. The original game configs were unchanged at the final pre-reboot check.

The next validation requires a system restart, then successful nvidia-smi, vulkaninfo and glxinfo checks before game launch and two-client multiplayer testing.

Not yet verified:

- An actual game downloading completely, starting under Proton on Steam Deck, creating a lobby and joining it from a second machine.
- Photon/EOS-specific games and 32-bit multiplayer.
- SteamOS runtime packaging, controller navigation and Flatpak Steam.

Not implemented:

- Authenticated Online-Fix sessions, hoster/drive downloads and CAPTCHA interaction (source-page handoff is available).
- Standalone Fix Repair installation. Full catalog scans run automatically in the background.
- Universal AppImage release packaging for the fork.

A native build or an installation test with a dummy executable is not evidence that a real game's multiplayer works.

## Launch checks on 2026-12-03

After reboot, NVIDIA 620.85.02, Vulkan and OpenGL detect the RTX 4060. No Asteroids reaches its menu; the user confirmed Spacewar presence and working Steam invitations. A second-player session is still unverified.

A disappearing Wine window triggered Xlib's fatal BadWindow handler during launch polling. The probe now tolerates BadWindow on its private display connection and forwards unrelated errors. A deterministic X11 test destroys a window during the real polling call; it fails with the previous code and passes with the fix.

The Igruha Minecraft Dungeons II bootstrapper reports Missing Gaming Services. Direct launch of its WinGDK shipping binary reaches the menu or intro, confirmed by the user. On Linux, Igruha now prefers a unique WinGDK shipping executable when MicrosoftGame.config exists. Multiple candidates retain the normal executable selection. This does not establish Xbox sign-in or multiplayer compatibility.

## Minecraft GDK online compatibility

The Igruha install is 1.1.1.0 with RUNE offline emulation; the local Online-Fix install is 1.1.3.0. Their binaries differ. The Igruha offline profile cannot be treated as an authenticated Xbox session, and its winmm.dll must not be detected as a Steam multiplayer fix. CorpaGames now excludes this known offline GDK layout from network-fix detection.

Runtime probes used separate prefixes and the existing Online-Fix install:

- CachyOS Proton 11: xgameruntime.dll is missing (126).
- Official x64 runtime from Microsoft.GDK.Windows 2610.0.9661: DLL loads, then Unreal reports GDK runtime is not available.
- GDK-Proton10-32: runtime loads, but the original XCurl fails to initialize.
- GDK-Proton with the upstream curl/certificate workaround: the game starts, then crashes in FMallocBinned2; -ansimalloc does not resolve it in this shipping build.

The upstream GDK-Proton README also states that XUser/Microsoft account login is not implemented. Minecraft online multiplayer is not working in these tests and is not advertised as supported. Experimental XCurl changes are restored after testing.

References: [Online-Fix game instructions](https://online-fix.me/games/officialservers/18302-minecraft-dungeons-ii-po-seti.html), [GDK-Proton limitations](https://github.com/Weather-OS/GDK-Proton), [official Microsoft runtime package](https://www.nuget.org/packages/Microsoft.GDK.Windows/2610.0.9661).
