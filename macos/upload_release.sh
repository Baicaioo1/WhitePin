#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

CMAKE_VER="$(sed -n 's/^project(WhitePin VERSION \([0-9.]*\).*/\1/p' "$ROOT_DIR/CMakeLists.txt" | head -n 1)"
RAW_TAG=""
NO_INSTALL=0
for arg in "$@"; do
    case "$arg" in
        --no-install) NO_INSTALL=1 ;;
        *)
            if [[ -z "$RAW_TAG" ]]; then
                RAW_TAG="$arg"
            fi
            ;;
    esac
done
if [[ -z "$RAW_TAG" ]]; then
    RAW_TAG="v${CMAKE_VER}"
fi
TAG="v${RAW_TAG#v}"
VERSION="${TAG#v}"
if [[ -n "$CMAKE_VER" && "$VERSION" != "$CMAKE_VER" ]]; then
    echo "ERROR: Tag ${TAG} does not match CMakeLists.txt version ${CMAKE_VER}" >&2
    exit 1
fi
REPO="${GITHUB_REPO:-Baicaioo1/WhitePin}"

echo "==> Preparing WhitePin ${TAG} (macOS)..."

NEED_DEPS=0
if ! command -v cmake >/dev/null 2>&1; then
    NEED_DEPS=1
fi
HAS_QT=0
for cand in \
    "${QT_PREFIX:-}" \
    "/opt/homebrew/opt/qt" \
    "/opt/homebrew/opt/qt@6" \
    "/opt/homebrew/opt/qtbase" \
    "/usr/local/opt/qt" \
    "/usr/local/opt/qt@6" \
    "/usr/local/opt/qtbase" \
    "${HOME}/Qt"/6.*/macos; do
    if [[ -n "$cand" ]] && [[ -d "${cand}/lib/cmake/Qt6" ]]; then
        HAS_QT=1
        break
    fi
done
if [[ "$HAS_QT" == "0" ]]; then
    NEED_DEPS=1
fi

if [[ "$NO_INSTALL" == "1" ]]; then
    BUILD_FLAGS=()
else
    BUILD_FLAGS=(--install)
fi
if [[ "$NEED_DEPS" == "1" ]]; then
    BUILD_FLAGS=(--install-deps ${BUILD_FLAGS[@]+"${BUILD_FLAGS[@]}"})
fi

chmod +x macos/build_macos.sh
VERSION="$VERSION" ./macos/build_macos.sh ${BUILD_FLAGS[@]+"${BUILD_FLAGS[@]}"}

DMG_FILE="dist/WhitePin-v${VERSION}-macos.dmg"
PKG_FILE="dist/WhitePin-v${VERSION}-macos.pkg"
SUM_FILE="dist/SHA256SUMS.txt"

if [[ ! -f "$DMG_FILE" || ! -f "$PKG_FILE" ]]; then
    echo "ERROR: Expected macOS artifacts missing in dist/ ($DMG_FILE, $PKG_FILE)" >&2
    exit 1
fi

if ! command -v gh >/dev/null 2>&1; then
    if command -v brew >/dev/null 2>&1; then
        echo "==> Installing GitHub CLI (gh) via Homebrew..."
        brew install gh
    else
        echo "ERROR: GitHub CLI (gh) not found. Install it from https://cli.github.com/ first." >&2
        exit 1
    fi
fi

if ! gh auth status >/dev/null 2>&1; then
    echo "==> Please sign in to GitHub CLI (gh auth login)..."
    gh auth login --web -p https
fi

if [[ -z "${HTTPS_PROXY:-}" && -z "${https_proxy:-}" ]] && command -v scutil >/dev/null 2>&1; then
    _proxy_info="$(scutil --proxy 2>/dev/null || true)"
    _https_enable="$(printf '%s\n' "$_proxy_info" | awk '/HTTPSEnable/ {print $3; exit}')"
    _https_host="$(printf '%s\n' "$_proxy_info" | awk '/HTTPSProxy/ {print $3; exit}')"
    _https_port="$(printf '%s\n' "$_proxy_info" | awk '/HTTPSPort/ {print $3; exit}')"
    if [[ "$_https_enable" == "1" && -n "$_https_host" && -n "$_https_port" ]]; then
        export HTTPS_PROXY="http://${_https_host}:${_https_port}"
        export HTTP_PROXY="${HTTP_PROXY:-http://${_https_host}:${_https_port}}"
    fi
fi

echo "==> Uploading macOS artifacts to ${REPO} Release ${TAG}..."
if gh release view "$TAG" --repo "$REPO" >/dev/null 2>&1; then
    gh release upload "$TAG" "$DMG_FILE" "$PKG_FILE" "$SUM_FILE" --repo "$REPO" --clobber
else
    NOTES_TMP="$(mktemp)"
    python3 - "$VERSION" "$NOTES_TMP" << 'PYEOF' || cp CHANGELOG.md "$NOTES_TMP"
import re, sys, pathlib
ver, out_path = sys.argv[1], sys.argv[2]
changelog = pathlib.Path("CHANGELOG.md").read_text(encoding="utf-8")
m = re.search(rf"^##\s+v?{re.escape(ver)}\b[^\n]*\n(.*?)(?=\n##\s+|\Z)", changelog, re.M | re.S)
section = m.group(1).strip() if m else f"- WhitePin v{ver} macOS 原生版发布"
pathlib.Path(out_path).write_text(
    f"<!-- WHITEPIN_CHANGELOG_START -->\n{section}\n<!-- WHITEPIN_CHANGELOG_END -->\n",
    encoding="utf-8",
)
PYEOF
    gh release create "$TAG" "$DMG_FILE" "$PKG_FILE" "$SUM_FILE" \
        --repo "$REPO" \
        --title "WhitePin ${TAG}" \
        --notes-file "$NOTES_TMP"
    rm -f "$NOTES_TMP"
fi

gh workflow run sync-readme.yml --repo "$REPO" >/dev/null 2>&1 || true

echo "==> Done! Uploaded macOS assets to https://github.com/${REPO}/releases/tag/${TAG}"
