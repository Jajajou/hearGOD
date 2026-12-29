#!/usr/bin/env bash
set -euo pipefail

# Manual install script for hearGOD.app -> /Applications/hearGOD.app
# Do NOT run from automated tests.

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${REPO_ROOT}/build"
APP_SRC="${BUILD_DIR}/hearGOD_app_artefacts/Release/hearGOD.app"
APP_DEST="/Applications/hearGOD.app"

CMAKE_ARGS=(-S "${REPO_ROOT}" -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF)
if [[ -d "${REPO_ROOT}/build/_deps/juce-src" ]]; then
    CMAKE_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_JUCE="${REPO_ROOT}/build/_deps/juce-src")
fi

cmake "${CMAKE_ARGS[@]}"

if command -v "${HOME}/.local/bin/xep-hang" >/dev/null 2>&1; then
    "${HOME}/.local/bin/xep-hang" cmake --build "${BUILD_DIR}" --parallel 4 --target hearGOD_app
else
    cmake --build "${BUILD_DIR}" --parallel 4 --target hearGOD_app
fi

if [[ ! -d "${APP_SRC}" ]]; then
    echo "Error: built app bundle not found at ${APP_SRC}" >&2
    exit 1
fi

echo "Installing ${APP_SRC} -> ${APP_DEST}..."
rm -rf "${APP_DEST}"
cp -R "${APP_SRC}" "${APP_DEST}"

echo "Signing ${APP_DEST} (ad-hoc)..."
codesign --force --deep --sign - "${APP_DEST}"

echo "Installed hearGOD to ${APP_DEST}"
