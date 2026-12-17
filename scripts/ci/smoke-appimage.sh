#!/usr/bin/env bash
set -euo pipefail
IMAGE="$(readlink -f "$1")"
PROBE="$(mktemp -d)"
cleanup() {
    result=$?
    trap - EXIT
    if [[ -n "${APP_PID:-}" ]]; then
        kill "$APP_PID" 2>/dev/null || true
        wait "$APP_PID" 2>/dev/null || true
    fi
    rm -rf "$PROBE" 2>/dev/null || true
    exit "$result"
}
trap cleanup EXIT
cd "$PROBE"
"$IMAGE" --appimage-extract >/dev/null
APP="$PROBE/squashfs-root"
test -f "$APP/usr/plugins/sqldrivers/libqsqlite.so"
mkdir -p home data config cache runtime tmp
chmod 700 runtime
export HOME="$PROBE/home" XDG_DATA_HOME="$PROBE/data" XDG_CONFIG_HOME="$PROBE/config"
export XDG_CACHE_HOME="$PROBE/cache" XDG_RUNTIME_DIR="$PROBE/runtime" TMPDIR="$PROBE/tmp"
unset QT_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH LD_LIBRARY_PATH LD_PRELOAD PYTHONHOME PYTHONPATH
export PATH=/usr/bin:/bin LANG=C.UTF-8
"$APP/usr/helpers/python3" - <<'PY'
import bz2, lzma, sqlite3, ssl, tarfile, urllib.request, zipfile
from pathlib import Path
print(ssl.OPENSSL_VERSION)
with urllib.request.urlopen('https://github.com/DraimCiDo/CorpaGames', timeout=60) as response:
    assert response.status == 200
Path('payload.txt').write_text('CorpaGames packaging check')
with zipfile.ZipFile('payload.zip', 'w') as archive: archive.write('payload.txt')
with tarfile.open('payload.tar.xz', 'w:xz') as archive: archive.add('payload.txt')
PY
"$APP/usr/helpers/7z" x -y -o7z-test payload.zip >/dev/null
"$APP/usr/helpers/unzip" -q payload.zip -d unzip-test
mkdir tar-test
PATH="$APP/usr/helpers:$PATH" "$APP/usr/helpers/tar" -xf payload.tar.xz -C tar-test
cmp payload.txt 7z-test/payload.txt
cmp payload.txt unzip-test/payload.txt
cmp payload.txt tar-test/payload.txt
# A plugin from a different Qt build must not override this image's matching plugin.
OLD="$XDG_DATA_HOME/CorpaGames/CorpaGames/plugins/igruha"
mkdir -p "$OLD"
printf '%s' '{"id":"igruha","name":"Old Qt plugin","library":"igruha_plugin","version":"99.0.0","apiVersion":4,"minArachnel":"0.1.0"}' > "$OLD/plugin.json"
printf '%s' 'incompatible Qt library fixture' > "$OLD/libigruha_plugin.so"
APPIMAGE="$IMAGE" QT_QPA_PLATFORM="${SMOKE_QPA_PLATFORM:-offscreen}" \
    QT_QUICK_BACKEND="${SMOKE_QUICK_BACKEND-software}" QSG_RHI_BACKEND=opengl \
    "$APP/AppRun" > startup.log 2>&1 &
APP_PID=$!
for ((i=0;i<60;i++)); do
    if ! kill -0 "$APP_PID" 2>/dev/null; then cat startup.log; exit 1; fi
    if grep -q 'applyCatalogFilter' startup.log; then break; fi
    sleep 1
done
sleep 3
kill -0 "$APP_PID"
for source in freetp igruha online-fix; do
    grep -E "Plugin loaded: $source .*squashfs-root/usr/bin/plugins" startup.log
done
if grep -Ei 'failed to load component|module .* is not installed|Cannot load library|undefined symbol|version .* not found|No GLSL shader code found|Failed to build graphics pipeline|Failed to initialize graphics backend|Failed to create RHI' startup.log; then
    exit 1
fi
VERSION="$(cat "$APP/usr/share/corpagames/VERSION")"
grep -F "CorpaGames $VERSION started" startup.log
grep -F "Exec=\"$IMAGE\" %u" "$XDG_DATA_HOME/applications/arachnel-url-handler.desktop"
cat "$APP/usr/share/corpagames/build-report.json"
echo 'AppImage GUI, source plugins, Python HTTPS and archive tools passed'
