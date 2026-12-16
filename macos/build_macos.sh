#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-macos}"
DIST_DIR="${DIST_DIR:-$ROOT_DIR/dist}"
VERSION="${VERSION:-1.1.0}"
RUN_TESTS="${RUN_TESTS:-1}"
PACKAGE_DMG="${PACKAGE_DMG:-1}"

# Auto-detect Qt 6 prefix if QT_PREFIX is not explicitly set
if [[ -z "${QT_PREFIX:-}" ]]; then
    for cand in \
        "/opt/homebrew/opt/qt" \
        "/opt/homebrew/opt/qt@6" \
        "/usr/local/opt/qt" \
        "/usr/local/opt/qt@6" \
        "${HOME}/Qt"/6.*/macos; do
        if [[ -d "${cand}/lib/cmake/Qt6" ]]; then
            QT_PREFIX="$cand"
            break
        fi
    done
fi

if [[ -z "${QT_PREFIX:-}" ]] || [[ ! -d "${QT_PREFIX}/lib/cmake/Qt6" ]]; then
    echo "ERROR: Qt 6 SDK not found. Set QT_PREFIX or install Qt6 (e.g. brew install qt)." >&2
    exit 1
fi

echo "==> Using Qt6 at: ${QT_PREFIX}"

# Build macos/AppIcon.icns from resources/app_icon_1024.png
SRC_ICON="$ROOT_DIR/resources/app_icon_1024.png"
if [[ ! -f "$SRC_ICON" ]]; then
    SRC_ICON="$ROOT_DIR/resources/app_icon.png"
fi
ICONSET_DIR="$ROOT_DIR/macos/AppIcon.iconset"
ICNS_PATH="$ROOT_DIR/macos/AppIcon.icns"
rm -rf "$ICONSET_DIR"
mkdir -p "$ICONSET_DIR"

for sz in 16 32 128 256 512; do
    sips -z "$sz" "$sz" "$SRC_ICON" --out "$ICONSET_DIR/icon_${sz}x${sz}.png" >/dev/null
    sz2=$((sz * 2))
    sips -z "$sz2" "$sz2" "$SRC_ICON" --out "$ICONSET_DIR/icon_${sz}x${sz}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET_DIR" -o "$ICNS_PATH"
rm -rf "$ICONSET_DIR"
echo "==> Built macOS AppIcon.icns"

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GENERATOR_ARGS=(-G Ninja)
fi

rm -rf "$BUILD_DIR"
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" "${GENERATOR_ARGS[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
    -DCMAKE_PREFIX_PATH="$QT_PREFIX"

NCPU="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
cmake --build "$BUILD_DIR" --parallel "$NCPU"

if [[ "$RUN_TESTS" == "1" ]]; then
    echo "==> Running whitepin_tests..."
    TEST_BIN="$BUILD_DIR/whitepin_tests"
    if [[ ! -x "$TEST_BIN" && -x "$BUILD_DIR/Release/whitepin_tests" ]]; then
        TEST_BIN="$BUILD_DIR/Release/whitepin_tests"
    fi
    if [[ -z "${DISPLAY:-}" ]] && [[ "${FORCE_COCOA_TESTS:-0}" != "1" ]]; then
        # Use offscreen only if no GUI session, or default Cocoa when logged into desktop
        if pgrep -x WindowServer >/dev/null 2>&1; then
            "$TEST_BIN"
        else
            QT_QPA_PLATFORM=offscreen "$TEST_BIN"
        fi
    else
        "$TEST_BIN"
    fi
fi

APP_BUNDLE="$BUILD_DIR/WhitePin.app"
if [[ ! -d "$APP_BUNDLE" && -d "$BUILD_DIR/Release/WhitePin.app" ]]; then
    APP_BUNDLE="$BUILD_DIR/Release/WhitePin.app"
fi
if [[ ! -d "$APP_BUNDLE" ]]; then
    echo "ERROR: WhitePin.app not found in $BUILD_DIR" >&2
    exit 1
fi

mkdir -p "$DIST_DIR"
OUT_APP="$DIST_DIR/WhitePin.app"
rm -rf "$OUT_APP"
cp -R "$APP_BUNDLE" "$OUT_APP"
mkdir -p "$OUT_APP/Contents/Resources"
cp "$ICNS_PATH" "$OUT_APP/Contents/Resources/AppIcon.icns"

MACDEPLOYQT="${QT_PREFIX}/bin/macdeployqt"
if [[ ! -x "$MACDEPLOYQT" ]]; then
    MACDEPLOYQT="$(command -v macdeployqt || true)"
fi
if [[ -n "$MACDEPLOYQT" && -x "$MACDEPLOYQT" ]]; then
    echo "==> Running macdeployqt..."
    "$MACDEPLOYQT" "$OUT_APP" -always-overwrite
fi

echo "==> Ad-hoc code signing WhitePin.app..."
codesign --force --deep --sign - "$OUT_APP"

if [[ "$PACKAGE_DMG" == "1" ]]; then
    DMG_STAGE="$BUILD_DIR/dmg_stage"
    DMG_PATH="$DIST_DIR/WhitePin-v${VERSION}-macos.dmg"
    rm -rf "$DMG_STAGE" "$DMG_PATH"
    mkdir -p "$DMG_STAGE"
    cp -R "$OUT_APP" "$DMG_STAGE/WhitePin.app"
    ln -s /Applications "$DMG_STAGE/Applications"
    hdiutil create -volname "WhitePin v${VERSION}" \
        -srcfolder "$DMG_STAGE" \
        -ov -format UDZO \
        "$DMG_PATH"
    rm -rf "$DMG_STAGE"
    shasum -a 256 "$DMG_PATH"
    echo "==> Packaged $DMG_PATH"
fi
