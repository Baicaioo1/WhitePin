<div align="center">

<img src="../resources/app_icon.png" alt="WhitePin" width="72" height="72" />

# WhitePin

Lightweight native screenshot, annotation, pinning, and in-place translation tool

<p>
  <a href="https://github.com/Baicaioo1/WhitePin/releases/tag/v1.3.7"><img src="https://img.shields.io/badge/release-v1.3.7-0A84FF?style=flat-square&labelColor=18181B" alt="Release v1.3.7" /></a>
  <img src="https://img.shields.io/badge/platform-macOS%2014%2B%20%7C%20Windows%2010%2F11-27272A?style=flat-square&labelColor=18181B" alt="Platform" />
  <a href="https://github.com/Baicaioo1/WhitePin/actions"><img src="https://img.shields.io/github/actions/workflow/status/Baicaioo1/WhitePin/release.yml?branch=main&style=flat-square&label=CI&labelColor=18181B" alt="CI Status" /></a>
  <a href="../LICENSE"><img src="https://img.shields.io/badge/license-MIT-27272A?style=flat-square&labelColor=18181B" alt="MIT License" /></a>
</p>

[Download](#download) · [Features](#features) · [Changelog](../CHANGELOG.md) · [简体中文](../README.md)

<br />

<img src="assets/showcase-capture-translate.png" width="860" alt="WhitePin capture and in-place translation" />

</div>

<a id="download"></a>

## Download

| Platform | Packages | Requirements |
| :--- | :--- | :--- |
| **macOS** | [PKG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-macos.pkg) (`26.8 MB`) · [DMG](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-macos.dmg) (`30.2 MB`) | macOS 14+ · Apple Silicon / Intel |
| **Windows** | [Setup](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-win64-Setup.exe) (`9.63 MB`) · [Portable](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/WhitePin-v1.3.7-win64-portable.zip) (`11.3 MB`) | Windows 10/11 (x64) |

<sub>Checksums: [SHA256SUMS.txt](https://github.com/Baicaioo1/WhitePin/releases/download/v1.3.7/SHA256SUMS.txt) · All versions: [GitHub Releases](https://github.com/Baicaioo1/WhitePin/releases)</sub>

<a id="features"></a>

## Features

- **Native and tiny** — Built in C++20 and Qt 6 Widgets directly atop OS capture and hardware video APIs.
- **Pixel-precise selection** — 4×4 px element snapping, scroll depth switching, and clean capsule step badges.
- **In-place translation** — 16 providers (including free Google and Gemini); press `T` to translate inline and `Tab` to compare.
- **Scrolling capture & recording** — Auto/manual scrolling stitcher plus native H.264 `.mov` / `.mp4` / `.gif` recording.
- **Pinning & offline OCR** — Always-on-top floating pins with scroll zoom/opacity and built-in OS offline OCR.
- **In-app updates** — Verified checksums, app-cache `.pkg` handoff to macOS Installer, and seamless Windows upgrades.

<table>
  <tr>
    <td width="50%" align="center">
      <img src="assets/showcase-settings.png" width="420" alt="Preferences" /><br />
      <sub>Preferences · 16 translation engines &amp; parameters</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/showcase-updater-popup.png" width="420" alt="Updater and translation popup" /><br />
      <sub>Updater center &amp; standalone translation popup</sub>
    </td>
  </tr>
</table>

<details>
<summary><strong>What's New · v1.3.7 (2026-12-25)</strong></summary>

- Fixed Windows remote-desktop scrolling capture visibility and upgraded auto top/bottom scrolling stitching; cached `SCContentFilter` on macOS.
- Sped up first macOS capture with async `ScreenCaptureKit` warm-up, display topology caching, and trimmed full-screen copies.
- Fixed macOS permission onboarding continuation and button overflow; refined macOS menu bar grouping and added one-click GIF recording.
- Unified dark graphite palette across platforms, upgraded DPR-aware vector icons and anti-aliased borders, and added recording resolution/countdown/annotation/post-record actions.

Full history in [CHANGELOG.md](../CHANGELOG.md).
</details>

<details>
<summary><strong>Shortcuts</strong></summary>

| Action | macOS | Windows |
| :--- | :---: | :---: |
| Start smart capture | `⌥ 1` | `F1` |
| Pin clipboard / selection | `⌥ 3` | `F3` |
| Show / hide all pins | `⌥ ⇧ 3` | `Shift + F3` |
| Disable click-through | `⌥ ⌃ T` | `Ctrl + Alt + T` |
| Offline OCR | `O` | `O` |
| In-place / popup translate | `T` / `⇧ T` | `T` / `Shift + T` |
| Annotate / zoom / opacity pin | `Space` / Scroll / `⌘ Scroll` | `Space` / Scroll / `Ctrl + Scroll` |

</details>

<details>
<summary><strong>First Launch &amp; Permissions</strong></summary>

- **macOS**: Open-source ad-hoc signed builds. If Gatekeeper blocks launch, right-click → Open or run `xattr -cr "/Applications/WhitePin.app"`. Grant **Screen Recording** (required) and **Accessibility** (snapping & auto-scroll).
- **Windows**: If SmartScreen appears, click **More info → Run anyway**.

</details>

<details>
<summary><strong>Architecture &amp; Build</strong></summary>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/architecture-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="assets/architecture-light.svg" />
    <img src="assets/architecture-dark.svg" width="840" alt="WhitePin architecture" />
  </picture>
</p>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/hotupdate-dark.svg" />
    <source media="(prefers-color-scheme: light)" srcset="assets/hotupdate-light.svg" />
    <img src="assets/hotupdate-dark.svg" width="840" alt="WhitePin update pipeline" />
  </picture>
</p>

```bash
# macOS
./macos/upload_release.sh v1.3.7

# Windows (VS 2022 + Qt 6.8 + Ninja)
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```

</details>

<br />

<div align="center">

<sub>[WhitePin](https://github.com/Baicaioo1/WhitePin) · [WhiteSee](https://github.com/Baicaioo1/WhiteSee) · [WhiteDesk](https://github.com/Baicaioo1/WhiteDesk) · [WhitePaste](https://github.com/Baicaioo1/WhitePaste)</sub><br />
<sub>MIT License © 2026 Baicaioo1</sub>

</div>
