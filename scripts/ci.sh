#!/bin/bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${HEARGOD_CI_BUILD_DIR:-$REPO_ROOT/build}"
RUN_NGHE_THU=0

for arg in "$@"; do
    case "$arg" in
        --nghe-thu) RUN_NGHE_THU=1 ;;
        -h|--help)
            echo "Usage: $0 [--nghe-thu]"
            echo "  Runs local CMake configure, Release build (tests + app + CLI), and ctest."
            echo "  Env: HEARGOD_CI_BUILD_DIR, HEARGOD_JUCE_DIR"
            exit 0
            ;;
        *)
            echo "Unknown option: $arg" >&2
            exit 2
            ;;
    esac
done

run_queued() {
    if [ -x "$HOME/.local/bin/xep-hang" ]; then
        "$HOME/.local/bin/xep-hang" "$@"
    else
        "$@"
    fi
}

CMAKE_ARGS=(
    -S "$REPO_ROOT"
    -B "$BUILD_DIR"
    -DCMAKE_BUILD_TYPE=Release
    -DBUILD_TESTING=ON
)

if [ -n "${HEARGOD_JUCE_DIR:-}" ] && [ -d "$HEARGOD_JUCE_DIR" ]; then
    CMAKE_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_JUCE="$HEARGOD_JUCE_DIR")
elif [ -d "$REPO_ROOT/build/_deps/juce-src" ]; then
    CMAKE_ARGS+=(-DFETCHCONTENT_SOURCE_DIR_JUCE="$REPO_ROOT/build/_deps/juce-src")
fi

echo "[CI] Configuring ($BUILD_DIR)..."
cmake "${CMAKE_ARGS[@]}"

echo "[CI] Building hearGOD_tests, hearGOD_app, hearGOD..."
run_queued cmake --build "$BUILD_DIR" --parallel 4 --target hearGOD_tests hearGOD_app hearGOD

APP_BUNDLE="$BUILD_DIR/hearGOD_app_artefacts/Release/hearGOD.app"
APP_BIN="$APP_BUNDLE/Contents/MacOS/hearGOD"
CLI_BIN="$BUILD_DIR/hearGOD"

echo "[CI] Verifying real app & CLI binaries..."
test -x "$APP_BIN"
test -f "$APP_BUNDLE/Contents/Info.plist"
file "$APP_BIN" | grep -q "Mach-O.*executable"
codesign -s - --deep --force "$APP_BUNDLE" >/dev/null
codesign --verify --deep --strict "$APP_BUNDLE"
test -x "$CLI_BIN"
"$CLI_BIN" --help >/dev/null

echo "[CI] Running tests..."
ctest --test-dir "$BUILD_DIR" --output-on-failure --output-junit "$BUILD_DIR/test-results.xml"

if [ "$RUN_NGHE_THU" -eq 1 ] && [ -x "$REPO_ROOT/.agents/skills/nghe-thu/check.sh" ]; then
    echo "[CI] Running nghe-thu non-intrusive checks..."
    "$REPO_ROOT/.agents/skills/nghe-thu/check.sh" layout
    if [ -f "$REPO_ROOT/hrtf/ari/dtf_nh1230.sofa" ]; then
        "$REPO_ROOT/.agents/skills/nghe-thu/check.sh" probe "$REPO_ROOT/hrtf/ari/dtf_nh1230.sofa" "$REPO_ROOT"/eq/*.txt
    fi
fi

echo "[CI] Passed."
