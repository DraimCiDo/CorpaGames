# Comparison: onlinefix-linux and Arachnel

Reviewed source revisions: Arachnel `94992c9`; FreeTP plugin `796d482`; ZzEdovec/onlinefix-linux `8652898` (v2.7.1). These findings come from source inspection, not multiplayer benchmarks.

| Area | onlinefix-linux | Arachnel / CorpaGames decision |
| --- | --- | --- |
| Source catalogs | Accepts a Hydra OnlineFix source; aria2 downloads | Keep Arachnel's plugin contract and torrent queue; add a public Online-Fix page/torrent adapter |
| DLL overrides | `FixParser::parseDlls` scans shipped DLLs and winmm.txt/dlllist.txt | Existing FreeTP `linux_fix_launch.cpp` already implements the same general strategy; retain it |
| FreeTP INI repair | Saves the real AppId and substitutes FakeAppId; changes ExtraProtection | Arachnel and its FreeTP plugin already have related repairs; do not indiscriminately replace AppIds |
| Photon launchers | Supplies or locates Newtonsoft.Json.dll | FreeTP helper already looks for this DLL, but its source checkout does not contain a bundled DLL; missing dependency remains a per-game issue |
| Steam overlay | Loads both Valve overlay architectures when enabled | Retain Arachnel's bitness filtering and special handling of OF.me DLLs rather than applying Valve preload to every game |
| Runtime selection | Selects Runtime 4 / Sniper / Soldier by GE generation; searches Steam libraries | Original Arachnel only considered Sniper/Soldier. CorpaGames now reads the selected Proton tool manifest first and uses GE generation only as fallback |
| Distribution support | README explicitly excludes Flatpak and Snap Steam | Preserve Arachnel's existing Steam root detection; this does not establish Flatpak compatibility without device testing |
| Compatibility claims | README reports limits for 32-bit OF, FreeTP 2026 fixes and FreeTP EOS fixes | Do not treat this implementation as a universal compatibility solution |

Useful code references:

- [OFLL runtime and launch process](https://github.com/ZzEdovec/onlinefix-linux/blob/8652898/src/app/modules/FilesWorker.php)
- [OFLL fix parsing](https://github.com/ZzEdovec/onlinefix-linux/blob/8652898/src/app/modules/FixParser.php)
- [OFLL declared compatibility](https://github.com/ZzEdovec/onlinefix-linux/blob/8652898/README.md)
- [Arachnel launch preparation](https://github.com/BadKiko/Arachnel/blob/94992c9/src/core/install/online_fix_overlay.cpp)

No OFLL source files or bundled binaries were copied. The runtime selector is a small independent implementation using Proton metadata. The Qt/C++ Arachnel application remains the base.
