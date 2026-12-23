<div align="center">

<img src="../resources/app_icon.png" alt="WhitePin Logo" width="88" height="88" />

# WhitePin

**Ultra-lightweight cross-platform native screenshot, annotation, desktop pin, scrolling capture, and in-place translation tool**

[简体中文](../README.md) | **English (Current)**

<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.0"><img src="https://img.shields.io/badge/release-v1.3.0-38BDF8?style=flat-square&labelColor=0F172A" alt="Release v1.3.0" /></a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11%20%7C%20macOS%2014%2B-64748B?style=flat-square&labelColor=0F172A" alt="Platform" />
  <img src="https://img.shields.io/badge/core-1.27%20MB-0A84FF?style=flat-square&labelColor=0F172A" alt="Core Size" />
  <img src="https://img.shields.io/badge/tests-29%2F29%20passed-22C55E?style=flat-square&labelColor=0F172A" alt="Tests" />
  <a href="https://github.com/Baicaioo1/WhitePin/actions"><img src="https://img.shields.io/github/actions/workflow/status/Baicaioo1/WhitePin/release.yml?branch=main&style=flat-square&label=CI&labelColor=0F172A" alt="CI Status" /></a>
  <a href="../LICENSE"><img src="https://img.shields.io/badge/license-MIT-64748B?style=flat-square&labelColor=0F172A" alt="MIT License" /></a>
</p>

[Download](#download) · [Visual Overview](#visual-overview) · [Hot Update](#hot-update) · [Comparison](#comparison) · [Shortcuts](#shortcuts) · [Architecture](#architecture) · [Changelog](../CHANGELOG.md)

<br />

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/hero-dark.svg" />
  <source media="(prefers-color-scheme: light)" srcset="assets/hero-light.svg" />
  <img src="assets/hero-dark.svg" width="100%" alt="WhitePin cross-platform native screenshot, in-place translation, desktop pin, and in-app hot-update workbench" />
</picture>

</div>

<br />

> No bloated 100+ MB Electron shells or tedious manual updates. **WhitePin** is built natively with C++20 and Qt 6 Widgets, directly tapping into OS-level screen capture, offline OCR, and hardware-accelerated video encoding on **Windows** and **macOS 14+**.

| Core Size | Runtime Dependencies | Translation Engines | Automated Tests |
| :---: | :---: | :---: | :---: |
| **1.27 MB**<br><sub>Windows `WhitePin.exe` · C++20</sub> | **0 Heavy Frameworks**<br><sub>No Electron / WebEngine / Qml / Svg</sub> | **16 Providers**<br><sub>Free Google · Gemini · In-Place</sub> | **29 / 29 PASS**<br><sub>Desktop & offscreen CI gates</sub> |

---

### What's New · `v1.3.0` (2026-12-24)

- **Smart External Re-Selection**: Moving the cursor outside an active selection continues live window/element detection with a Liquid Glass dashed highlight (`Tab`/scroll cycles depth, click switches selection immediately, drag draws a custom rect).
- **Unified White-Tile Blue-Logo Icon (WhiteSee Family)**: Rebuilt to match WhiteSee's exact `82.8%` (`212×212 @ 256`) white rounded-square tile with tight bottom-weighted shadow, blue gradient landscape card, and anchored cobalt pushpin across both `.icns` and `.ico`.
- **Two-Level Settings & Apple Liquid Glass UI**: Top segmented major-category bar + left sub-category sidebar across 10 focused pages, paired with animated switches, sliding glass capsules, and refreshed translucent panels across all popups and toolbars.
- **Upgraded Hot Update & Mirror Routing**: First-launch silent check, `auto / mirror / direct` route strategy with parallel latency probing (`ghfast` / `gh-proxy` / `wget.la` / `jsDelivr` fallback), payload magic-header validation, and exit/file-lock verification before relaunching with `--post-update`.
- **Startup & Privilege Elevation**: Windows Task Scheduler `HighestAvailable` autostart (no UAC prompt, graceful Run-key fallback) plus one-click elevate-restart; macOS `LaunchAgents` (`ProcessType=Interactive` / `Aqua`) and permission relaunch guidance.
- **60 FPS Recording, MOV Container & 3 Recording Modes**: Supports `15 / 24 / 30 / 60 FPS` and QuickTime `.mov` / `.mp4` / `.gif` (up to 28 Mbps) across **Region**, **App Window** (macOS `SCStream` isolated window capture; Windows live-tracking high-precision thread), and **Full Screen** modes.
- **Stability & Crash Hardening**: Atomic worker shutdown flags, safe `shared_ptr` macOS download delegate lifetime, save-dialog re-entrancy guard, single-instance relaunch wait window, and hidden dialog timer cleanup.

<details>
<summary>View recent version history (from CHANGELOG.md)</summary>

#### v1.2.1 (2026-12-23)

- **Fixed macOS Capture Overlay Displacement & Click Offset**: Frameless `Qt::Window` overlay with `NSScreenSaverWindowLevel` Cocoa frame sync and Retina/ScreenCaptureKit coordinate alignment.
- **Fixed Pin & Translation Popup Click-Jump Edge Cases**: Added `3px` drag deadzone, `LeftButton` guard, and explicit `(0, 0)` pin placement fix.
- **Refined App Icon Proportions**: Enlarged frosted screenshot card and compacted pushpin.

#### v1.2.0 (2026-12-17)

- **Dual-Platform In-App Hot Update (one-click replace & relaunch)**:
  - **Windows Installer**: Downloads `Setup.exe` in-app, validates the PE header, spawns a detached updater that waits for exit, runs a silent overwrite upgrade, and relaunches the new `WhitePin.exe`.
  - **Windows Portable**: Downloads and extracts `.zip` in-app, checks directory write permissions, incrementally replaces binaries via `robocopy` while preserving `whitepin.ini`, and relaunches automatically (gracefully falls back to Downloads on read-only/protected paths).
  - **macOS Native**: Fetches the `.pkg` package and verifies `CFBundleIdentifier`; atomically replaces writable `.app` bundles and strips quarantine attributes; elevates via native system authorization for `/Applications`; falls back smoothly to Downloads when launched from a read-only `.dmg`, `AppTranslocation`, or canceled authorization.
  - **Rate-Limit Fallback**: Parses GitHub Release HTML when API rate limits are hit so release notes and matching installers still load reliably.
- **Fixed Windows Installer Chinese Encoding**: Added UTF-8 BOM to `packaging/WhitePin.iss` to resolve garbled checkbox labels when built on English CI runners.
- **Persistent macOS Settings**: Stores `whitepin.ini` inside `~/Library/Application Support/WhitePin/` (auto-migrating legacy in-bundle configs) so in-app upgrades never lose settings.

#### v1.1.1 (2026-12-17)

- **App Icon Refresh (aligned with WhiteDesk family)**: Full-bleed blue gradient rounded tile (`#42B4FF → #525CF0`) with frosted glass card and minimal white 2D pushpin.
- **Added Windows Setup Installer (`.exe`)**: Inno Setup installer (`WhitePin-v1.1.1-win64-Setup.exe`) with desktop shortcut, optional autostart, and config-preserving upgrades alongside the portable build.
- **Smart Update Package Matching**: Installer builds prefer `.exe`, portable builds prefer `.zip`; slimmed macOS `.dmg` by removing redundant nested `.pkg`.

#### v1.1.0 (2026-12-17)

- **Full macOS 14+ Native Client**: Built on `ScreenCaptureKit`, `AXUIElement` + `CGWindowList`, `CGEvent` scrolling capture, `AVAssetWriter` H.264 recording, `Vision` offline OCR, `Carbon` global hotkeys, `NSURLSession` proxy-aware networking, `NSWindow` floating pins, and `LaunchAgents` autostart.
- **macOS TCC Permission Guide**: Live status indicators and one-click deep links for Screen Recording and Accessibility permissions.
- **Update Center & Dual-Platform CI**: Unified update dialog synced bidirectionally with Preferences, plus GitHub Actions release & test workflows.

#### v1.0.0 (2026-12-03)

- Initial release with 4×4 px element snapping, frosted-glass annotation toolbar, numbered badges, multi-pin windows, adaptive scrolling capture, native MP4/GIF region recording, offline OCR, 16 translation providers with in-place overlay translation, and dark theme.

Full history: [CHANGELOG.md](../CHANGELOG.md).
</details>

---

<a id="download"></a>

## Download & Install

| Platform | Variant | Size | Direct Download (latest `v1.3.0`) |
| :--- | :--- | :---: | :--- |
| **Windows 10/11 (x64)** | Setup Installer (Recommended) | `CI Auto` | [<img src="https://img.shields.io/badge/Setup-v1.3.0-2B7DA3?style=flat-square&labelColor=0F172A" height="22" alt="Windows Setup">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/WhitePin-v1.3.0-win64-Setup.exe) |
| **Windows 10/11 (x64)** | Portable Archive | `10.8 MB` | [<img src="https://img.shields.io/badge/Portable-v1.3.0-559EC4?style=flat-square&labelColor=0F172A" height="22" alt="Windows Portable">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/WhitePin-v1.3.0-win64-portable.zip) |
| **macOS 14+ (Apple / Intel)** | DMG Image | `Mac Upload` | [<img src="https://img.shields.io/badge/DMG-macOS%2014%2B-000000?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS DMG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/WhitePin-v1.3.0-macos.dmg) |
| **macOS 14+ (Apple / Intel)** | PKG Installer (Hot-Update Default) | `Mac Upload` | [<img src="https://img.shields.io/badge/PKG-macOS%2014%2B-0A84FF?style=flat-square&logo=apple&logoColor=white" height="22" alt="macOS PKG">](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.0/WhitePin-v1.3.0-macos.pkg) |

> [!TIP]
> **In-App Hot Update**: Starting with `v1.2.0`, click **Update & Restart** inside the update prompt to download, verify, replace the old version, and relaunch automatically while preserving `whitepin.ini` and all API keys.

> [!NOTE]
> **First-launch OS security prompts (unsigned open-source builds)**
> - **Windows SmartScreen**: Click **More info → Run anyway** if Windows prompts about an unrecognized publisher.
> - **macOS Gatekeeper**: `Control`-click `WhitePin.app` and choose **Open**, or run `xattr -cr "/Applications/WhitePin.app"` once in Terminal.

---

<a id="visual-overview"></a>

## Visual Overview

### 1. Smart Annotation Toolbar, Gradient Badges & In-Place Translation

A translucent floating toolbar with adaptive secondary controls. Press `T` inside a capture to translate detected text lines **in place** (`Tab` instantly toggles between original and translated text).

<p align="center">
  <img src="assets/showcase-capture-translate.png" width="100%" alt="WhitePin UI: floating annotation toolbar, gradient step badges, and in-place overlay translation" />
</p>

### 2. macOS-Style Preferences & 16 Translation Engines

Built-in zero-key Google Translate (inherits system proxy) alongside Gemini, OpenAI, Claude, DeepSeek, Qwen-MT, GLM, SiliconFlow, DeepL, Baidu Translate, and custom JSON endpoints.

<p align="center">
  <img src="assets/showcase-settings.png" width="100%" alt="WhitePin UI: macOS-style preferences and 16 translation engine presets" />
</p>

### 3. In-App Hot-Update Center & Side-by-Side Translation Popup

Automatic update checks and mute toggles sync bidirectionally between Preferences and the update modal. Press `Shift + T` during capture to open a compact side-by-side translation popup.

<p align="center">
  <img src="assets/showcase-updater-popup.png" width="100%" alt="WhitePin UI: in-app updater dialog and standalone translation popup" />
</p>

<a id="hot-update"></a>

### 4. Dual-Platform In-App Hot-Update Pipeline

Falls back to saving into Downloads only when in-place replacement is impossible (read-only/protected directory, launching directly from `.dmg` or `AppTranslocation`, or canceled admin authorization).

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/hotupdate-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="assets/hotupdate-light.svg" />
    <img src="assets/hotupdate-dark.svg" width="100%" alt="WhitePin dual-platform in-app hot-update flow diagram" />
  </picture>
</p>

---

<a id="comparison"></a>

## Comparison

| Feature | **WhitePin** | Snipaste | PixPin | CleanShot X |
| :--- | :---: | :---: | :---: | :---: |
| **Native Platforms** | **Windows + macOS 14+** | Win + macOS | Win + macOS | macOS only |
| **Architecture** | **Lightweight C++20 / Qt 6** | Lightweight capture/pin | All-in-one suite | Commercial utility |
| **4×4 px Element Snapping** | **Yes (scroll hierarchy)** | Yes | Yes | Window-level mostly |
| **Adaptive Scrolling Capture** | **Yes (auto / manual)** | — | Yes | Yes |
| **In-Place Overlay Translation** | **Yes (16 engines + Tab)** | — | Popup only | — |
| **Native H.264 / GIF Recording** | **Yes (MF / AVAssetWriter)** | — | Yes | Yes |
| **In-App Hot Update** | **Yes (auto replace & restart)** | Built-in | Built-in | Built-in |
| **Open Source / Free** | **MIT Open Source** | Free (Pro paid) | Free (Membership) | Paid |

---

<a id="shortcuts"></a>

## Default Shortcuts & System Permissions

| Action | Windows Default | macOS Default |
| :--- | :---: | :---: |
| Start Smart Capture | `F1` | `Option + 1` |
| Pin Clipboard / Selection | `F3` | `Option + 3` |
| Show / Hide All Pins | `Shift + F3` | `Option + Shift + 3` |
| Release All Click-Through Pins | `Ctrl + Alt + T` | `Option + Control + T` |
| Offline OCR in Capture | `O` | `O` |
| In-Place Translation / Popup | `T` / `Shift + T` | `T` / `Shift + T` |
| Edit Pin / Zoom / Opacity | `Space` / Scroll / `Ctrl + Scroll` | `Space` / Scroll / `Ctrl/Cmd + Scroll` |

> All global shortcuts can be customized or cleared under **Preferences → General & Capture**.

<details>
<summary><strong>macOS Permissions Guide (Screen Recording &amp; Accessibility)</strong></summary>

1. **Screen Recording (Required)**: Needed for screenshots, scrolling capture, screen recording, and offline OCR. Relaunch WhitePin once after granting access.
2. **Accessibility (Recommended)**: Enables 4×4 px UI control snapping and automatic scroll-wheel injection during scrolling capture.

Detailed notes (Chinese): [macos/使用说明.txt](../macos/使用说明.txt).

</details>

---

<a id="architecture"></a>

## Dual-Platform Native Architecture

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/architecture-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="assets/architecture-light.svg" />
    <img src="assets/architecture-dark.svg" width="100%" alt="WhitePin C++20 + Qt 6 Widgets dual-platform native architecture diagram" />
  </picture>
</p>

- **Safe Config Persistence**: Portable Windows builds keep `whitepin.ini` beside the executable (preserved across installer upgrades); macOS stores it in `~/Library/Application Support/WhitePin/` with automatic legacy migration.
- **Strict Dependency Budget**: CI enforces zero bundling of `Qt6Svg`, `Qt6Network`, `Qt6Qml`, or `Qt6WebEngine` to keep binary size and idle memory minimal.

---

<details>
<summary><strong>Developers: Local Builds, README Sync &amp; Releases</strong></summary>

#### macOS (build, test, install & upload)
```bash
./macos/upload_release.sh v1.3.0
# Local build only:
./macos/build_macos.sh --install-deps --install
```

#### Windows (VS 2022 + Qt 6.8 + Ninja + optional Inno Setup 6)
```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```

#### Release & README Auto-Sync
```bash
git tag -a v1.3.0 -m "WhitePin v1.3.0"
git push origin v1.3.0
python3 scripts/sync_readme.py --fetch-release
python3 scripts/sync_readme.py --check
```

> GitHub Actions runs [`sync-readme.yml`](../.github/workflows/sync-readme.yml) automatically to keep the Chinese `README.md`, `docs/release_meta.json`, and Hero SVGs synced with releases and `CHANGELOG.md`.

</details>

---

<div align="center">

<sub>Released under the <a href="../LICENSE">MIT License</a> · Feedback &amp; bug reports welcome via <a href="https://github.com/Baicaioo1/WhitePin/issues">Issues</a></sub>

</div>
