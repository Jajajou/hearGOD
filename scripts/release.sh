#!/bin/bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-}"
if [ -z "$VERSION" ] || [ "$VERSION" = "-h" ] || [ "$VERSION" = "--help" ]; then
    echo "Usage: $0 <version> [--static] [--bundle-sofa <path>] [--publish]"
    echo "Example: $0 v0.4.0 --static"
    exit 1
fi
shift

USE_STATIC=0
SOFA_PATH=""
PUBLISH=0

while [ $# -gt 0 ]; do
    case "$1" in
        --static) USE_STATIC=1; shift ;;
        --bundle-sofa) SOFA_PATH="${2:-}"; shift 2 ;;
        --publish) PUBLISH=1; shift ;;
        *) echo "Unknown option: $1" >&2; exit 2 ;;
    esac
done

run_queued() {
    if [ -x "$HOME/.local/bin/xep-hang" ]; then
        "$HOME/.local/bin/xep-hang" "$@"
    else
        "$@"
    fi
}

BUILD_DIR="$REPO_ROOT/build-release"
DIST_DIR="$REPO_ROOT/dist"
mkdir -p "$DIST_DIR"

# Run local CI checks before packaging
HEARGOD_CI_BUILD_DIR="$REPO_ROOT/build" "$REPO_ROOT/scripts/ci.sh"

CMAKE_ARGS=(
    -S "$REPO_ROOT"
    -B "$BUILD_DIR"
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0
    -DBUILD_TESTING=OFF
)

if [ -d "$REPO_ROOT/build/_deps/juce-src" ]; then
    CMAKE_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_JUCE="$REPO_ROOT/build/_deps/juce-src")
fi

if [ "$USE_STATIC" -eq 1 ]; then
    DEPS_DIR="$BUILD_DIR/deps"
    mkdir -p "$DEPS_DIR"
    if [ ! -f "$DEPS_DIR/mysofa-install/lib/libmysofa.a" ]; then
        git clone --depth 1 https://github.com/hoene/libmysofa.git "$DEPS_DIR/libmysofa"
        cmake -B "$DEPS_DIR/libmysofa/build" -S "$DEPS_DIR/libmysofa" \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
            -DBUILD_TESTS=OFF -DBUILD_SHARED_LIBS=OFF \
            -DCMAKE_INSTALL_PREFIX="$DEPS_DIR/mysofa-install"
        run_queued cmake --build "$DEPS_DIR/libmysofa/build" --parallel 4
        cmake --install "$DEPS_DIR/libmysofa/build"
    fi
    if [ ! -f "$DEPS_DIR/portaudio-install/lib/libportaudio.a" ]; then
        git clone --depth 1 https://github.com/PortAudio/portaudio.git "$DEPS_DIR/portaudio"
        cmake -B "$DEPS_DIR/portaudio/build" -S "$DEPS_DIR/portaudio" \
            -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
            -DBUILD_SHARED_LIBS=OFF \
            -DCMAKE_INSTALL_PREFIX="$DEPS_DIR/portaudio-install"
        run_queued cmake --build "$DEPS_DIR/portaudio/build" --parallel 4
        cmake --install "$DEPS_DIR/portaudio/build"
    fi
    CMAKE_ARGS+=(
        -DPORTAUDIO_STATIC_LIB="$DEPS_DIR/portaudio-install/lib/libportaudio.a"
        -DMYSOFA_STATIC_LIB="$DEPS_DIR/mysofa-install/lib/libmysofa.a"
    )
fi

cmake "${CMAKE_ARGS[@]}"
run_queued cmake --build "$BUILD_DIR" --parallel 4 --target hearGOD_app hearGOD

APP="$BUILD_DIR/hearGOD_app_artefacts/Release/hearGOD.app"
if [ -n "$SOFA_PATH" ] && [ -f "$SOFA_PATH" ]; then
    mkdir -p "$APP/Contents/Resources/hrir"
    cp "$SOFA_PATH" "$APP/Contents/Resources/hrir/"
fi

codesign -s - --deep --force "$APP"

DMG_OUT="$DIST_DIR/hearGOD-${VERSION}.dmg"
rm -f "$DMG_OUT"

if command -v create-dmg >/dev/null 2>&1; then
    create-dmg \
        --volname "hearGOD ${VERSION}" \
        --window-pos 200 120 \
        --window-size 800 400 \
        --icon-size 100 \
        --app-drop-link 600 185 \
        "$DMG_OUT" \
        "$APP"
else
    STAGE_DIR="$BUILD_DIR/dmg-stage"
    rm -rf "$STAGE_DIR"
    mkdir -p "$STAGE_DIR"
    cp -R "$APP" "$STAGE_DIR/"
    ln -s /Applications "$STAGE_DIR/Applications"
    hdiutil create -volname "hearGOD ${VERSION}" -srcfolder "$STAGE_DIR" -ov -format UDZO "$DMG_OUT"
    rm -rf "$STAGE_DIR"
fi

echo "[CD] Created: $DMG_OUT"

if [ "$PUBLISH" -eq 1 ]; then
    gh release create "$VERSION" --title "hearGOD ${VERSION}" "$DMG_OUT"
fi
