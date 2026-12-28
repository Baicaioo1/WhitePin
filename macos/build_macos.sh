#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build-macos}"
DIST_DIR="${DIST_DIR:-$ROOT_DIR/dist}"
CMAKE_VER="$(sed -n 's/^project(WhitePin VERSION \([0-9.]*\).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1)"
VERSION="${VERSION:-${CMAKE_VER:-1.3.7}}"
RUN_TESTS="${RUN_TESTS:-1}"
PACKAGE_DMG="${PACKAGE_DMG:-1}"
INSTALL_DEPS=0
INSTALL_LOCAL=0
DO_CLEAN=0
DEV_MODE=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --install-deps) INSTALL_DEPS=1 ;;
        --install) INSTALL_LOCAL=1 ;;
        --skip-tests) RUN_TESTS=0 ;;
        --no-package) PACKAGE_DMG=0 ;;
        --clean) DO_CLEAN=1 ;;
        --dev) DEV_MODE=1; PACKAGE_DMG=0 ;;
        *)
            echo "Unknown option: $1" >&2
            echo "Usage: $0 [--dev] [--clean] [--install-deps] [--install] [--skip-tests] [--no-package]" >&2
            exit 2
            ;;
    esac
    shift
done

if [[ "$INSTALL_DEPS" == "1" ]]; then
    if ! command -v brew >/dev/null 2>&1; then
        echo "ERROR: Homebrew not found. Install Homebrew first (https://brew.sh) or set QT_PREFIX manually." >&2
        exit 1
    fi
    echo "==> Installing CMake, Ninja and Qt via Homebrew..."
    brew install cmake ninja qtbase
fi

# Auto-detect Qt 6 prefix if QT_PREFIX is not explicitly set
if [[ -z "${QT_PREFIX:-}" ]]; then
    for cand in \
        "/opt/homebrew/opt/qt" \
        "/opt/homebrew/opt/qt@6" \
        "/opt/homebrew/opt/qtbase" \
        "/usr/local/opt/qt" \
        "/usr/local/opt/qt@6" \
        "/usr/local/opt/qtbase" \
        "${HOME}/Qt"/6.*/macos; do
        if [[ -d "${cand}/lib/cmake/Qt6" ]]; then
            QT_PREFIX="$cand"
            break
        fi
    done
fi

if [[ -z "${QT_PREFIX:-}" ]] || [[ ! -d "${QT_PREFIX}/lib/cmake/Qt6" ]]; then
    echo "ERROR: Qt 6 SDK not found. Run with --install-deps (brew install cmake ninja qtbase) or set QT_PREFIX." >&2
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
if [[ ! -s "$ICNS_PATH" || "$SRC_ICON" -nt "$ICNS_PATH" ]]; then
    rm -rf "$ICONSET_DIR" "$ICNS_PATH"
    mkdir -p "$ICONSET_DIR"
    for sz in 16 32 128 256 512; do
        sips -z "$sz" "$sz" "$SRC_ICON" --out "$ICONSET_DIR/icon_${sz}x${sz}.png" >/dev/null
        sz2=$((sz * 2))
        sips -z "$sz2" "$sz2" "$SRC_ICON" --out "$ICONSET_DIR/icon_${sz}x${sz}@2x.png" >/dev/null
    done
    iconutil -c icns "$ICONSET_DIR" -o "$ICNS_PATH"
    rm -rf "$ICONSET_DIR"
    if [[ ! -s "$ICNS_PATH" ]]; then
        echo "ERROR: Failed to generate non-empty $ICNS_PATH" >&2
        exit 1
    fi
    echo "==> Built macOS AppIcon.icns ($(wc -c < "$ICNS_PATH" | tr -d ' ') bytes)"
else
    echo "==> Reusing up-to-date macOS AppIcon.icns"
fi

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
    GENERATOR_ARGS=(-G Ninja)
fi

if [[ "$DO_CLEAN" == "1" ]]; then
    rm -rf "$BUILD_DIR"
fi
BUILD_TYPE="Release"
if [[ "$DEV_MODE" == "1" ]]; then
    BUILD_TYPE="RelWithDebInfo"
fi
cmake -S "$ROOT_DIR" -B "$BUILD_DIR" "${GENERATOR_ARGS[@]}" \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 \
    -DCMAKE_PREFIX_PATH="$QT_PREFIX"

NCPU="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
cmake --build "$BUILD_DIR" --parallel "$NCPU"

if [[ "$RUN_TESTS" == "1" ]]; then
    echo "==> Running ctest (offscreen)..."
    ctest --test-dir "$BUILD_DIR" --output-on-failure
fi

if [[ "$DEV_MODE" == "1" ]]; then
    echo "==> Dev incremental build & tests complete: $BUILD_DIR"
    exit 0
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

# Resolve or create a persistent local signing identity so macOS TCC remembers
# Screen Recording & Accessibility grants across all future WhitePin updates.
LOCAL_SIGN_CN="WhitePin Local Signing"
SIGN_IDENTITY="${CODESIGN_IDENTITY:-}"

ensure_local_signing_identity() {
    local login_kc="${HOME}/Library/Keychains/login.keychain-db"
    if [[ ! -f "$login_kc" ]]; then
        login_kc="${HOME}/Library/Keychains/login.keychain"
    fi
    if [[ ! -f "$login_kc" ]]; then
        return 1
    fi
    if security find-identity -p codesigning "$login_kc" 2>/dev/null | grep -q "\"${LOCAL_SIGN_CN}\""; then
        SIGN_IDENTITY="$LOCAL_SIGN_CN"
        return 0
    fi
    if [[ -n "${CI:-}" ]]; then
        return 1
    fi
    if ! command -v openssl >/dev/null 2>&1; then
        return 1
    fi

    echo "==> Creating persistent local signing certificate '${LOCAL_SIGN_CN}'..."
    local tmp_dir
    tmp_dir="$(mktemp -d)"
    local pass="whitepin_local_cert"
    cat > "$tmp_dir/cert.cnf" <<EOF
[req]
distinguished_name = dn
x509_extensions = v3_codesign
prompt = no
[dn]
CN = ${LOCAL_SIGN_CN}
[v3_codesign]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = critical,codeSigning
EOF
    if openssl req -x509 -newkey rsa:2048 -nodes -days 3650 \
        -keyout "$tmp_dir/key.pem" -out "$tmp_dir/cert.pem" \
        -config "$tmp_dir/cert.cnf" >/dev/null 2>&1; then
        if ! openssl pkcs12 -export -legacy -out "$tmp_dir/cert.p12" \
            -inkey "$tmp_dir/key.pem" -in "$tmp_dir/cert.pem" \
            -passout "pass:${pass}" >/dev/null 2>&1; then
            openssl pkcs12 -export -out "$tmp_dir/cert.p12" \
                -inkey "$tmp_dir/key.pem" -in "$tmp_dir/cert.pem" \
                -passout "pass:${pass}" >/dev/null 2>&1 || true
        fi
        if [[ -s "$tmp_dir/cert.p12" ]]; then
            security import "$tmp_dir/cert.p12" -k "$login_kc" -P "$pass" \
                -T /usr/bin/codesign -A >/dev/null 2>&1 || true
            security add-trusted-cert -r trustRoot -p codeSign -k "$login_kc" "$tmp_dir/cert.pem" >/dev/null 2>&1 || true
        fi
    fi
    rm -rf "$tmp_dir"
    if security find-identity -p codesigning "$login_kc" 2>/dev/null | grep -q "\"${LOCAL_SIGN_CN}\""; then
        SIGN_IDENTITY="$LOCAL_SIGN_CN"
        return 0
    fi
    return 1
}

if [[ -z "$SIGN_IDENTITY" ]]; then
    ensure_local_signing_identity || true
fi

sign_bundle_inside_out() {
    local identity="$1"
    local outer_req="${2:-}"
    local target

    for sub in "$OUT_APP/Contents/PlugIns" "$OUT_APP/Contents/Frameworks"; do
        if [[ -d "$sub" ]]; then
            while IFS= read -r -d '' target; do
                codesign --force --timestamp=none --sign "$identity" "$target" || return 1
            done < <(find "$sub" -type f -name '*.dylib' -print0)
        fi
    done

    if [[ -d "$OUT_APP/Contents/Frameworks" ]]; then
        while IFS= read -r -d '' target; do
            codesign --force --timestamp=none --sign "$identity" "$target" || return 1
        done < <(find "$OUT_APP/Contents/Frameworks" -maxdepth 1 -type d -name '*.framework' -print0)
    fi

    if [[ -n "$outer_req" ]]; then
        codesign --force --timestamp=none --sign "$identity" --requirements "$outer_req" "$OUT_APP" || return 1
    else
        codesign --force --timestamp=none --sign "$identity" "$OUT_APP" || return 1
    fi
}

SIGNED_OK=0
if [[ -n "$SIGN_IDENTITY" ]]; then
    echo "==> Signing WhitePin.app inside-out with persistent identity '${SIGN_IDENTITY}'..."
    if [[ "$SIGN_IDENTITY" == "$LOCAL_SIGN_CN" ]]; then
        if sign_bundle_inside_out "$SIGN_IDENTITY" "=designated => identifier \"local.baicai.whitepin\" and certificate leaf[subject.CN] = \"${LOCAL_SIGN_CN}\""; then
            SIGNED_OK=1
        fi
    else
        if sign_bundle_inside_out "$SIGN_IDENTITY" ""; then
            SIGNED_OK=1
        fi
    fi
    if [[ "$SIGNED_OK" == "0" ]]; then
        echo "WARNING: Persistent signing failed (keychain may be locked); falling back to ad-hoc signing." >&2
    fi
fi
if [[ "$SIGNED_OK" == "0" ]]; then
    echo "==> Ad-hoc code signing WhitePin.app inside-out..."
    sign_bundle_inside_out "-" ""
fi
codesign --verify --deep --strict "$OUT_APP"

if [[ "$PACKAGE_DMG" == "1" ]]; then
    PKG_WORK="$BUILD_DIR/pkg_work"
    PKG_PATH="$DIST_DIR/WhitePin-v${VERSION}-macos.pkg"
    DMG_STAGE="$BUILD_DIR/dmg_stage"
    DMG_PATH="$DIST_DIR/WhitePin-v${VERSION}-macos.dmg"
    rm -rf "$PKG_WORK" "$DMG_STAGE" "$PKG_PATH" "$DMG_PATH"
    mkdir -p "$PKG_WORK" "$DMG_STAGE"

    PAYLOAD_PKG="$PKG_WORK/WhitePinPayload.pkg"
    PKG_ROOT="$PKG_WORK/root"
    COMPONENTS_PLIST="$PKG_WORK/components.plist"
    mkdir -p "$PKG_ROOT"
    ditto "$OUT_APP" "$PKG_ROOT/WhitePin.app"
    pkgbuild --analyze --root "$PKG_ROOT" "$COMPONENTS_PLIST" >/dev/null
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$COMPONENTS_PLIST" 2>/dev/null || \
        /usr/libexec/PlistBuddy -c "Add :0:BundleIsRelocatable bool false" "$COMPONENTS_PLIST"
    pkgbuild \
        --root "$PKG_ROOT" \
        --component-plist "$COMPONENTS_PLIST" \
        --install-location "/Applications" \
        --identifier "local.baicai.whitepin.pkg" \
        --version "$VERSION" \
        "$PAYLOAD_PKG"
    productbuild \
        --package "$PAYLOAD_PKG" \
        --identifier "local.baicai.whitepin.installer" \
        --version "$VERSION" \
        "$PKG_PATH"

    cp -R "$OUT_APP" "$DMG_STAGE/WhitePin.app"
    ln -s /Applications "$DMG_STAGE/Applications"
    cp "$ICNS_PATH" "$DMG_STAGE/.VolumeIcon.icns"
    if command -v SetFile >/dev/null 2>&1; then
        SetFile -a C "$DMG_STAGE" >/dev/null 2>&1 || true
    fi
    if [[ -f "$ROOT_DIR/macos/使用说明.txt" ]]; then
        cp "$ROOT_DIR/macos/使用说明.txt" "$DMG_STAGE/使用说明.txt"
    fi
    hdiutil create -volname "WhitePin v${VERSION}" \
        -srcfolder "$DMG_STAGE" \
        -ov -format UDZO \
        "$DMG_PATH"
    hdiutil verify "$DMG_PATH"
    rm -rf "$PKG_WORK" "$DMG_STAGE"

    (cd "$DIST_DIR" && shasum -a 256 "$(basename "$DMG_PATH")" "$(basename "$PKG_PATH")" > SHA256SUMS.txt)
    echo "==> Packaged $PKG_PATH and $DMG_PATH"
fi

if [[ "$INSTALL_LOCAL" == "1" ]]; then
    LSREG="/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister"
    echo "==> Installing WhitePin.app into /Applications..."
    pkill -x WhitePin >/dev/null 2>&1 || true
    for _i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
        pgrep -x WhitePin >/dev/null 2>&1 || break
        sleep 0.2
    done
    if pgrep -x WhitePin >/dev/null 2>&1; then
        pkill -9 -x WhitePin >/dev/null 2>&1 || true
        sleep 0.3
    fi
    BACKUP_DIR="${HOME}/Library/Application Support/WhitePin/backup"
    mkdir -p "$BACKUP_DIR"
    # Remove any previously backed-up .app bundles so LaunchServices never indexes stale icons/versions.
    find "$BACKUP_DIR" -maxdepth 1 -name "*.app" -exec rm -rf {} + 2>/dev/null || true
    if [[ -d "/Applications/WhitePin.app" ]]; then
        BACKUP_TGZ="$BACKUP_DIR/WhitePin-$(date +%Y%m%d_%H%M%S).tar.gz"
        tar -czf "$BACKUP_TGZ" -C /Applications WhitePin.app 2>/dev/null || true
        echo "    Archived previous WhitePin.app to $BACKUP_TGZ"
        # Retain only the latest 3 backups so disk usage stays bounded.
        ls -1t "$BACKUP_DIR"/WhitePin-*.tar.gz 2>/dev/null | tail -n +4 | while IFS= read -r old_bak; do
            [[ -n "$old_bak" ]] && rm -f -- "$old_bak"
        done
    fi
    if [[ -x "$LSREG" ]]; then
        "$LSREG" -u "$BUILD_DIR/WhitePin.app" >/dev/null 2>&1 || true
        "$LSREG" -u "$OUT_APP" >/dev/null 2>&1 || true
    fi
    rm -rf "/Applications/WhitePin.app"
    ditto "$OUT_APP" "/Applications/WhitePin.app"
    xattr -dr com.apple.quarantine "/Applications/WhitePin.app" >/dev/null 2>&1 || true
    touch "/Applications/WhitePin.app" \
          "/Applications/WhitePin.app/Contents/Info.plist" \
          "/Applications/WhitePin.app/Contents/Resources/AppIcon.icns"
    codesign --verify --strict "/Applications/WhitePin.app"
    if [[ -x "$LSREG" ]]; then
        "$LSREG" -f -R -trusted "/Applications/WhitePin.app" >/dev/null 2>&1 || true
    fi
    if [[ -z "${CI:-}" ]]; then
        killall Dock >/dev/null 2>&1 || true
        sleep 0.3
        open -a "/Applications/WhitePin.app" >/dev/null 2>&1 || true
    fi
    echo "==> Installed and relaunched /Applications/WhitePin.app"
    if [[ "$SIGNED_OK" == "1" ]]; then
        echo "    Signed with '${SIGN_IDENTITY}' — future updates will retain macOS TCC permissions automatically."
        echo "    (If upgrading from an older ad-hoc build, click '重置旧授权记录' once in WhitePin's permission dialog.)"
    fi
fi
