# WhitePin (v1.2.0)

<p align="left">
  <img src="resources/app_icon.png" alt="WhitePin Icon" width="96" />
</p>

**WhitePin** 是一款追求极致轻量与稳定性的跨平台桌面截图、标注、桌面贴图、滚动长截图、区域录屏、离线 OCR 与翻译工具（基于 C++20 与 Qt 6 Widgets 原生构建，无 `QtWebEngine`/`QtQml`/`QtNetwork` 等重型运行时依赖），现已整合 **Windows**（Win32 + WinRT + Media Foundation）与 **macOS**（ScreenCaptureKit + Vision + AVFoundation + Accessibility）双端代码，并与 `WhiteDesk` / `WhiteSee` 统一视觉语言与应用内更新中心。

## Download based on your OS

<table>
  <thead>
    <tr>
      <th align="left">OS</th>
      <th align="left">Download（点击直接下载 v1.2.0）</th>
    </tr>
  </thead>
  <tbody>
    <tr>
      <td>Windows</td>
      <td>
        <a href="https://github.com/Baicaioo1/WhitePin/releases/download/v1.2.0/WhitePin-v1.2.0-win64-Setup.exe"><img src="https://img.shields.io/badge/Setup-x64-2B7DA3?style=flat" height="24" alt="Windows Setup x64"></a><br>
        <a href="https://github.com/Baicaioo1/WhitePin/releases/download/v1.2.0/WhitePin-v1.2.0-win64-portable.zip"><img src="https://img.shields.io/badge/Portable-x64-559EC4?style=flat" height="24" alt="Windows Portable x64"></a>
      </td>
    </tr>
    <tr>
      <td>macOS</td>
      <td>
        <a href="https://github.com/Baicaioo1/WhitePin/releases/download/v1.2.0/WhitePin-v1.2.0-macos.dmg"><img src="https://img.shields.io/badge/DMG-macOS%2014%2B-000000?style=flat&logo=apple&logoColor=white" height="24" alt="macOS DMG"></a><br>
        <a href="https://github.com/Baicaioo1/WhitePin/releases/download/v1.2.0/WhitePin-v1.2.0-macos.pkg"><img src="https://img.shields.io/badge/PKG-macOS%2014%2B-0A84FF?style=flat&logo=apple&logoColor=white" height="24" alt="macOS PKG"></a>
      </td>
    </tr>
  </tbody>
</table>

> 更多历史版本见 [Releases](https://github.com/Baicaioo1/WhitePin/releases)。Windows 提供 **Setup x64（`.exe` 安装向导版）** 与 **Portable x64（免安装绿色便携版）**；macOS 提供拖放即用的 `.dmg` 与向导式安装的 `.pkg`。

## 核心特性（Windows & macOS 双端同步）

- **智能截图与精致标注**：多屏物理像素零偏差采集（支持混合 DPI / Retina），支持 4×4 px 级控件元素吸附与滚轮层级切换；提供矩形、椭圆、箭头、画笔、荧光笔、马赛克/高斯模糊、渐变胶囊序号标注与文字输入，支持截图圆角设置。
- **桌面贴图**：一键将选区或剪贴板图文固定至桌面最顶层，支持滚轮缩放、透明度调节、旋转翻转、鼠标穿透、缩略图折叠与二次标注。
- **自适应滚动长截图**：支持网页/应用中间局部滚动分栏（自动锁定并仅对变化分栏做垂直像素拼接），支持自动向下滚动或手动滚屏，Esc / 按钮随时结束。
- **原生区域录屏**：支持系统原生 H.264 `.mp4`（Windows Media Foundation / macOS `AVAssetWriter`）与 `.gif` 录制，可选含光标录制。
- **离线 OCR 与 16 家翻译引擎**：
  - 离线 OCR：Windows 调用 WinRT `Windows.Media.Ocr`（含小图自适应超分与深色反相增强）；macOS 调用 `Vision.framework` `VNRecognizeTextRequest`。
  - 翻译支持：**选区内原位覆盖翻译**（按 `Tab` 切换原文/译文）与**独立对照翻译弹窗**，内置免费 Google 翻译、Google Gemini、OpenAI、Claude、DeepSeek、阿里通义 Qwen-MT、智谱 GLM、硅基流动、DeepL、DeepLX、百度翻译及自定义 JSON 等 16 种服务配置。
- **应用内热更新与更新中心**：支持自动/手动检查 GitHub Releases 最新版本，弹窗展示「本次更新内容」；点击「立即更新并重启」即可在应用内完成下载、自动替换安装并重启拉起新版（仅受限只读环境或拒绝授权时回退手动向导），并在设置与更新弹窗间双向同步「自动检查更新」「不提示更新」与「忽略此版本」控制。

## macOS 系统权限指引

首次在 macOS（14.0+）启动 WhitePin 时会自动弹出系统权限引导（也可在托盘 **偏好设置 → 通用与截图 → macOS 系统权限** 查看实时授权状态）：

1. **屏幕录制权限（必需）**：用于截图、滚动长截图、区域录屏与 OCR；勾选后按系统提示重启一次 WhitePin 生效。
2. **辅助功能权限（推荐）**：用于应用内控件级 4×4 px 吸附与滚动长截图自动滚轮注入。

详细操作见 [macOS 使用说明](macos/使用说明.txt)。

## 默认快捷键

| 功能 | Windows 默认 | macOS 默认 |
| --- | --- | --- |
| 开始智能截图 | `F1` | `Option + 1` |
| 剪贴板 / 选区贴图 | `F3` | `Option + 3` |
| 显示 / 隐藏全部贴图 | `Shift + F3` | `Option + Shift + 3` |
| 解除所有鼠标穿透 | `Ctrl + Alt + T` | `Option + Control + T` |
| 截图中离线 OCR / 翻译 | `O` / `T`（弹窗 `Shift+T`） | `O` / `T`（弹窗 `Shift+T`） |

> 所有全局快捷键均可在 **偏好设置 → 通用与截图** 中自由修改或清空。

## 本地构建与真机测试

### macOS（macOS 14.0+，在 Mac mini 上一键构建并安装）

```bash
chmod +x macos/build_macos.sh macos/upload_release.sh
# 一键编译、跑单测、安装到 /Applications 并自动上传 macOS 的 .dmg / .pkg 到 GitHub Release：
./macos/upload_release.sh v1.2.0

# 若仅需本地编译打包（不上传）：
./macos/build_macos.sh --install-deps --install
```

输出位于 `dist/WhitePin.app`、`dist/WhitePin-v1.2.0-macos.dmg`、`dist/WhitePin-v1.2.0-macos.pkg` 与 `dist/SHA256SUMS.txt`。

### Windows（Visual Studio 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）

```powershell
powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package
```

输出位于 `dist/WhitePin`、`dist/WhitePin-v1.2.0-win64-portable.zip`（若本机装有 Inno Setup 6 也会同步生成 `dist/WhitePin-v1.2.0-win64-Setup.exe`）。

## 双端发版工作流

1. 推送 `v*` 版本标签后，[`.github/workflows/release.yml`](.github/workflows/release.yml) 会自动在 `windows-latest` 上编译测试并发布 `Setup.exe` 与 `Portable.zip` 到对应 GitHub Release；
2. 随后在 Mac mini 执行 `./macos/upload_release.sh v1.2.0` 编译测试并补传 macOS `.dmg` 与 `.pkg` 至同一 Release：

```bash
git tag v1.2.0
git push origin v1.2.0
```
