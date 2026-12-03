# Source provenance

- Application base: [BadKiko/Arachnel](https://github.com/BadKiko/Arachnel), revision `94992c9`. Existing notices and attribution are retained. The inspected revision has no top-level LICENSE file; this document does not assign a replacement license to that code.
- Vendored FreeTP source: [BadKikoSecond/arachnel_freetp_plugin](https://github.com/BadKikoSecond/arachnel_freetp_plugin), revision `796d482`, under `sources/freetp/`. Changes are limited to in-repository SDK paths, subdirectory-safe build outputs and optional runtime bundling. Existing source notices are retained; the inspected checkout has no top-level LICENSE file.
- [BadKiko/steam-online-fix-launcher](https://github.com/BadKiko/steam-online-fix-launcher) was inspected as a reference. Its application sources were not copied.
- [ZzEdovec/onlinefix-linux](https://github.com/ZzEdovec/onlinefix-linux), revision `8652898`, was inspected as a reference. Its AGPL-3.0 source files and bundled binaries were not copied.
- QmlMaterial is fetched at the revision pinned in the root CMake file. Its upstream notices apply.

Game files, Online-Fix DLLs, account credentials and downloaded torrents are not included in this repository. Existing upstream application resources remain as supplied by Arachnel.
