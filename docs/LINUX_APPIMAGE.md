# Linux AppImage

The x86_64 AppImage contains Qt, QML modules, libtorrent, the FreeTP/Online-Fix/Igruha plugins, Python, CA certificates, 7-Zip, unzip, and tar. These tools don't need to be installed separately.

The host supplies glibc 2.35 or newer and its graphics drivers. Native Steam is required for Steam-based game features. Proton and Windows prerequisites are managed separately by the launcher. Steam Deck hardware hasn't been physically tested.

## Run

Download the AppImage from [GitHub Releases](https://github.com/DraimCiDo/CorpaGames/releases), allow it to run as an executable, and open it. From a terminal:

```sh
chmod +x CorpaGames-0.1.1-x86_64.AppImage
./CorpaGames-0.1.1-x86_64.AppImage
```

If FUSE mounting is unavailable, the runtime also supports extraction without installing FUSE packages:

```sh
APPIMAGE_EXTRACT_AND_RUN=1 ./CorpaGames-0.1.1-x86_64.AppImage
```

On Steam Deck, first launch it in Desktop Mode. You can then add the AppImage as a non-Steam game and open it from Gaming Mode. The launcher is a native Linux application, so don't force Proton for the AppImage itself. Windows games use the Proton version selected inside CorpaGames.

## Bundle behavior

Built-in source plugins are loaded from the AppImage so a plugin previously installed by a different Qt build cannot override the matching bundled build. Other plugin IDs still load from application data. Existing libraries, settings and saves aren't reset.

Bundled Qt libraries and helper paths are isolated from Proton and external desktop programs. A bundled Python fallback is available to Proton. Source sync and archive installation use the packaged tools.

## Rebuild and verify

The `Portable Linux AppImage` workflow builds on Ubuntu 22.04 with Qt 6.8.3. Tool downloads are pinned by SHA256 in `scripts/ci/appimage-dependencies.json`. Mutable upstream `continuous` assets must be reviewed and their checksums updated when they change.

`package-appimage.sh` builds all native plugins and tests, stages dependencies, resolves their shared-library closure, removes host graphics/libc libraries, audits every packaged ELF for glibc requirements, and creates the image. `build-report.json` records the source commit, Qt version, glibc requirement and source plugins.

The workflow runs the extracted image in minimal Ubuntu 22.04 and Debian 12 containers. It checks startup, matching source-plugin loading, HTTPS through the bundled Python, ZIP extraction through 7-Zip and unzip, and tar.xz extraction. The Ubuntu test verifies that host Qt, Python and 7-Zip aren't installed.

For debugging or replacing dynamically linked libraries, extract the image with `--appimage-extract`. Bundled notices are under `usr/share/licenses` and `usr/python`; component provenance is in `THIRD_PARTY.md`.
