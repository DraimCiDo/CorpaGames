#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${BUILD_DIR:-${ROOT}/build-linux}"
DIST="${DIST_DIR:-${ROOT}/dist-linux}"
APPDIR="${DIST}/AppDir"
VERSION="${ARACHNEL_VERSION:-$(cat "${ROOT}/VERSION")}"
TOOLS="${DIST}/tools"
export NO_STRIP=1 APPIMAGE_EXTRACT_AND_RUN=1
cmake -S "${ROOT}" -B "${BUILD}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-${QT_ROOT_DIR:-}}" \
    -DARACHNEL_VERSION="${VERSION}" -DARACHNEL_FAST_BUILD=OFF \
    -DFETCHCONTENT_BASE_DIR="${FETCHCONTENT_BASE_DIR:-${ROOT}/.cache/fetchcontent}"
cmake --build "${BUILD}" -j"${BUILD_JOBS:-2}"
ctest --test-dir "${BUILD}" --output-on-failure
python3 "${ROOT}/scripts/ci/appimage-tools.py" "${TOOLS}"
QMAKE="${QMAKE:-${QT_ROOT_DIR}/bin/qmake}"
QT_PREFIX="$("${QMAKE}" -query QT_INSTALL_PREFIX)"
export QMAKE QML_SOURCES_PATHS="${ROOT}/qml:${BUILD}/qml_modules"
python3 "${ROOT}/scripts/ci/appimage-bundle.py" stage --build "${BUILD}" \
    --appdir "${APPDIR}" --tools "${TOOLS}" --qt "${QT_PREFIX}"
ln -sf qtplugin "${TOOLS}/linuxdeploy-plugin-qt"
export PATH="${TOOLS}:${PATH}"
"${TOOLS}/linuxdeploy" --appdir "${APPDIR}" --plugin qt \
    --executable "${APPDIR}/usr/bin/arachnel_app" \
    --library "${APPDIR}/usr/lib/libqml_material.so" \
    --desktop-file "${APPDIR}/corpagames.desktop" --icon-file "${APPDIR}/arachnel.png" \
    --deploy-deps-only "${APPDIR}/usr/bin/plugins" \
    --deploy-deps-only "${APPDIR}/usr/python" \
    --custom-apprun "${ROOT}/packaging/linux/AppRun"
python3 "${ROOT}/scripts/ci/appimage-bundle.py" finalize --appdir "${APPDIR}" --qt "${QT_PREFIX}"
# Keep source plugins built with this Qt/SDK ahead of plugins from another Linux package.
cp "${ROOT}/packaging/linux/AppRun" "${APPDIR}/AppRun"
chmod +x "${APPDIR}/AppRun"
OUT="${DIST}/CorpaGames-${VERSION}-x86_64.AppImage"
ARCH=x86_64 "${TOOLS}/appimagetool" --runtime-file "${TOOLS}/runtime" "${APPDIR}" "${OUT}"
chmod +x "${OUT}"
sha256sum "${OUT}"
