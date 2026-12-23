#!/usr/bin/env python3
"""Auto-sync WhitePin README.md, docs/release_meta.json, and Hero SVGs.

Zero third-party dependencies (Python 3 standard library only).
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import re
import sys
import tempfile
import urllib.error
import urllib.request

GITHUB_REPO = "Baicaioo1/WhitePin"


def format_size(num_bytes: int) -> str:
    mb = num_bytes / (1024 * 1024)
    if mb >= 10:
        return f"{mb:.1f} MB"
    if mb >= 1:
        return f"{mb:.2f} MB"
    kb = num_bytes / 1024
    return f"{kb:.0f} KB"


def read_cmake_version(root: pathlib.Path) -> str:
    cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    m = re.search(r"project\(\s*WhitePin\s+VERSION\s+(\d+\.\d+\.\d+)", cmake)
    if not m:
        raise ValueError("Cannot find project(WhitePin VERSION X.Y.Z) in CMakeLists.txt")
    return m.group(1)


def count_provider_presets(root: pathlib.Path) -> int:
    path = root / "src" / "translate" / "translator.cpp"
    if not path.exists():
        return 16
    text = path.read_text(encoding="utf-8")
    m = re.search(r"providerPresets\(\)\s*\{(.*?)\n\}", text, re.S)
    if not m:
        return 16
    # Match multi-line preset structs only (exclude single-line model arrays ending with '},').
    count = len(re.findall(r'^\s*\{QStringLiteral\("[^"]+"\),\s*$', m.group(1), re.M))
    return count if count > 0 else 16


def count_test_suites(root: pathlib.Path) -> int:
    path = root / "tests" / "test_core.cpp"
    if not path.exists():
        return 24
    text = path.read_text(encoding="utf-8")
    m = re.search(r"ALL\s+(\d+)\s+WHITEPIN\s+TEST\s+SUITES\s+PASSED", text)
    return int(m.group(1)) if m else 24


def parse_changelog(root: pathlib.Path) -> list[dict[str, str]]:
    text = (root / "CHANGELOG.md").read_text(encoding="utf-8")
    pattern = re.compile(
        r"^##\s+v?(\d+\.\d+\.\d+)(?:\s*\(([^)]+)\))?\s*\n(.*?)(?=\n##\s+v?\d+\.\d+\.\d+|\Z)",
        re.M | re.S,
    )
    entries: list[dict[str, str]] = []
    for m in pattern.finditer(text):
        entries.append(
            {
                "version": m.group(1).strip(),
                "date": (m.group(2) or "").strip(),
                "body": m.group(3).strip(),
            }
        )
    return entries


def fetch_release_sizes(version: str) -> dict[str, str]:
    sizes: dict[str, str] = {}
    key_map = {
        f"WhitePin-v{version}-win64-Setup.exe": "win_setup_size",
        f"WhitePin-v{version}-win64-portable.zip": "win_portable_size",
        f"WhitePin-v{version}-macos.dmg": "mac_dmg_size",
        f"WhitePin-v{version}-macos.pkg": "mac_pkg_size",
    }

    api_url = f"https://api.github.com/repos/{GITHUB_REPO}/releases/tags/v{version}"
    headers = {
        "Accept": "application/vnd.github+json",
        "User-Agent": f"WhitePin-ReadmeSync/{version}",
    }
    token = os.environ.get("GITHUB_TOKEN", "").strip()
    if token:
        headers["Authorization"] = f"Bearer {token}"

    try:
        req = urllib.request.Request(api_url, headers=headers)
        with urllib.request.urlopen(req, timeout=15) as resp:
            payload = json.loads(resp.read().decode("utf-8", errors="ignore"))
        for asset in payload.get("assets") or []:
            name = str(asset.get("name") or "")
            sz = asset.get("size")
            if name in key_map and isinstance(sz, int) and sz > 0:
                sizes[key_map[name]] = format_size(sz)
        if sizes:
            return sizes
    except Exception as exc:
        print(f"WARN: GitHub API fetch failed for v{version}: {exc}", file=sys.stderr)

    # Fallback: non-rate-limited expanded_assets HTML endpoint
    html_url = f"https://github.com/{GITHUB_REPO}/releases/expanded_assets/v{version}"
    try:
        req = urllib.request.Request(html_url, headers={"User-Agent": f"WhitePin-ReadmeSync/{version}"})
        with urllib.request.urlopen(req, timeout=15) as resp:
            html = resp.read().decode("utf-8", errors="ignore")
        for chunk in html.split("<li"):
            for fname, meta_key in key_map.items():
                if fname in chunk:
                    sm = re.search(r"(\d+(?:\.\d+)?\s*(?:MB|KB|Bytes))", chunk)
                    if sm:
                        sizes[meta_key] = sm.group(1).strip()
    except Exception as exc:
        print(f"WARN: GitHub HTML fallback failed for v{version}: {exc}", file=sys.stderr)
    return sizes


def replace_block(text: str, name: str, body: str) -> str:
    start = f"<!-- AUTO:{name}:START -->"
    end = f"<!-- AUTO:{name}:END -->"
    pattern = re.compile(re.escape(start) + r".*?" + re.escape(end), re.S)
    replacement = f"{start}\n{body.strip()}\n{end}"
    if not pattern.search(text):
        raise ValueError(f"Missing marker pair {start} .. {end} in README.md")
    return pattern.sub(lambda _: replacement, text, count=1)


def update_hero_svg(svg_text: str, version: str, core_mb: str, providers: int) -> str:
    svg_text = re.sub(
        r'(id="auto-hero-version"[^>]*>)[^<]*(</text>)',
        rf"\g<1>v{version}\g<2>",
        svg_text,
    )
    svg_text = re.sub(
        r'(id="auto-hero-core"[^>]*>)[^<]*(</text>)',
        rf"\g<1>{core_mb} 核心\g<2>",
        svg_text,
    )
    svg_text = re.sub(
        r'(id="auto-hero-providers"[^>]*>)[^<]*(</text>)',
        rf"\g<1>{providers} 翻译引擎\g<2>",
        svg_text,
    )
    return svg_text


def render_badges(version: str, core_mb: str, suites: int) -> str:
    ver_esc = version.replace("-", "--")
    return (
        f'<p>\n'
        f'  <a href="https://github.com/{GITHUB_REPO}/releases/tag/v{version}"><img src="https://img.shields.io/badge/release-v{ver_esc}-38BDF8?style=flat-square&labelColor=0F172A" alt="Release v{version}" /></a>\n'
        f'  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11%20%7C%20macOS%2014%2B-64748B?style=flat-square&labelColor=0F172A" alt="Platform" />\n'
        f'  <img src="https://img.shields.io/badge/core-{core_mb.replace(" ", "%20")}-0A84FF?style=flat-square&labelColor=0F172A" alt="Core Size" />\n'
        f'  <img src="https://img.shields.io/badge/tests-{suites}%2F{suites}%20passed-22C55E?style=flat-square&labelColor=0F172A" alt="Tests" />\n'
        f'  <a href="https://github.com/{GITHUB_REPO}/actions"><img src="https://img.shields.io/github/actions/workflow/status/{GITHUB_REPO}/release.yml?branch=main&style=flat-square&label=CI&labelColor=0F172A" alt="CI Status" /></a>\n'
        f'  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-64748B?style=flat-square&labelColor=0F172A" alt="MIT License" /></a>\n'
        f'</p>'
    )


def render_kpi(core_mb: str, providers: int, suites: int) -> str:
    return (
        "| 核心体积 | 运行时依赖 | 翻译引擎 | 自动化测试 |\n"
        "| :---: | :---: | :---: | :---: |\n"
        f"| **{core_mb}**<br><sub>Windows `WhitePin.exe` · C++20</sub> "
        "| **0 重型框架**<br><sub>无 Electron / WebEngine / Qml / Svg</sub> "
        f"| **{providers} 家接口**<br><sub>含免费 Google · Gemini · 原位译</sub> "
        f"| **{suites} / {suites} PASS**<br><sub>桌面与 offscreen 双模式门禁</sub> |"
    )


def render_whats_new(version: str, entries: list[dict[str, str]]) -> str:
    current = next((e for e in entries if e["version"] == version), entries[0] if entries else None)
    if not current:
        return f"### 最新版本 · v{version}\n\n- 查看 [CHANGELOG.md](CHANGELOG.md) 获取完整更新说明。"

    header_date = f"（{current['date']}）" if current["date"] else ""
    lines = [f"### 最新更新 · `v{current['version']}` {header_date}", "", current["body"]]

    history = [e for e in entries if e["version"] != current["version"]][:3]
    if history:
        lines.extend(["", "<details>", "<summary>查看近期历史版本变更（来自 CHANGELOG.md）</summary>", ""])
        for h in history:
            hdate = f" ({h['date']})" if h["date"] else ""
            lines.append(f"#### v{h['version']}{hdate}")
            lines.append("")
            lines.append(h["body"])
            lines.append("")
        lines.extend([f"完整记录见 [CHANGELOG.md](CHANGELOG.md)。", "</details>"])
    return "\n".join(lines)


def size_label(raw: str) -> str:
    return f"`{raw}`" if raw else "_待上传_"


def render_downloads(version: str, meta: dict[str, str]) -> str:
    base = f"https://github.com/{GITHUB_REPO}/releases/download/v{version}"
    win_setup = size_label(meta.get("win_setup_size", ""))
    win_port = size_label(meta.get("win_portable_size", ""))
    mac_dmg = size_label(meta.get("mac_dmg_size", ""))
    mac_pkg = size_label(meta.get("mac_pkg_size", ""))
    return (
        "| 平台 | 推荐版本 | 体积 | 直接下载（自动同步至最新正式版） |\n"
        "| :--- | :--- | :---: | :--- |\n"
        f"| **Windows 10/11 (x64)** | 安装向导版（推荐） | {win_setup} | "
        f"[<img src=\"https://img.shields.io/badge/Setup-v{version}-2B7DA3?style=flat-square&labelColor=0F172A\" height=\"22\" alt=\"Windows Setup\">]({base}/WhitePin-v{version}-win64-Setup.exe) |\n"
        f"| **Windows 10/11 (x64)** | 免安装便携版 | {win_port} | "
        f"[<img src=\"https://img.shields.io/badge/Portable-v{version}-559EC4?style=flat-square&labelColor=0F172A\" height=\"22\" alt=\"Windows Portable\">]({base}/WhitePin-v{version}-win64-portable.zip) |\n"
        f"| **macOS 14+ (Apple / Intel)** | DMG 拖放版 | {mac_dmg} | "
        f"[<img src=\"https://img.shields.io/badge/DMG-macOS%2014%2B-000000?style=flat-square&logo=apple&logoColor=white\" height=\"22\" alt=\"macOS DMG\">]({base}/WhitePin-v{version}-macos.dmg) |\n"
        f"| **macOS 14+ (Apple / Intel)** | PKG 安装包（热更新默认） | {mac_pkg} | "
        f"[<img src=\"https://img.shields.io/badge/PKG-macOS%2014%2B-0A84FF?style=flat-square&logo=apple&logoColor=white\" height=\"22\" alt=\"macOS PKG\">]({base}/WhitePin-v{version}-macos.pkg) |"
    )


def render_build_cmd(version: str) -> str:
    return (
        "#### macOS（Mac mini 一键编译、测试、安装并上传）\n"
        "```bash\n"
        f"./macos/upload_release.sh v{version}\n"
        "# 仅本地编译打包（不上传）：\n"
        "./macos/build_macos.sh --install-deps --install\n"
        "```\n"
        f"产物：`dist/WhitePin.app`、`dist/WhitePin-v{version}-macos.dmg`、`dist/WhitePin-v{version}-macos.pkg` 与 `dist/SHA256SUMS.txt`。\n\n"
        "#### Windows（VS 2022 + Qt 6.8 + Ninja + 可选 Inno Setup 6）\n"
        "```powershell\n"
        "powershell -ExecutionPolicy Bypass -File scripts/build_release.ps1 -Package\n"
        "```\n"
        f"产物：`dist/WhitePin`、`dist/WhitePin-v{version}-win64-portable.zip`（本机有 Inno Setup 6 时同步产出 `WhitePin-v{version}-win64-Setup.exe`）。\n\n"
        "#### 发版与 README 自动同步\n"
        "```bash\n"
        f"git tag -a v{version} -m \"WhitePin v{version}\"\n"
        f"git push origin v{version}\n"
        "# 本地预览/校验同步结果：\n"
        "python3 scripts/sync_readme.py --fetch-release\n"
        "python3 scripts/sync_readme.py --check\n"
        "```"
    )


def sync_repo(root: pathlib.Path, fetch_release: bool = False, check_only: bool = False) -> int:
    version = read_cmake_version(root)
    providers = count_provider_presets(root)
    suites = count_test_suites(root)
    entries = parse_changelog(root)

    meta_path = root / "docs" / "release_meta.json"
    meta: dict[str, str] = {}
    if meta_path.exists():
        meta = json.loads(meta_path.read_text(encoding="utf-8"))

    if meta.get("version") != version:
        meta["version"] = version
        for k in ("win_setup_size", "win_portable_size", "mac_dmg_size", "mac_pkg_size"):
            meta[k] = ""

    matched = next((e for e in entries if e["version"] == version), None)
    if matched and matched.get("date"):
        meta["release_date"] = matched["date"]

    exe_candidates = [
        root / "build" / "WhitePin.exe",
        root / "dist" / "WhitePin_new" / "WhitePin.exe",
        root / "dist" / "WhitePin" / "WhitePin.exe",
    ]
    existing_exes = [p for p in exe_candidates if p.exists()]
    if existing_exes:
        exe_path = max(existing_exes, key=lambda p: p.stat().st_mtime)
        meta["win_core_mb"] = format_size(exe_path.stat().st_size)
    meta.setdefault("win_core_mb", "1.27 MB")

    if fetch_release:
        fetched = fetch_release_sizes(version)
        meta.update(fetched)

    core_mb = meta["win_core_mb"]
    new_meta_text = json.dumps(meta, indent=2, ensure_ascii=False) + "\n"

    readme_path = root / "README.md"
    old_readme = readme_path.read_text(encoding="utf-8")
    new_readme = old_readme
    new_readme = replace_block(new_readme, "BADGES", render_badges(version, core_mb, suites))
    new_readme = replace_block(new_readme, "KPI", render_kpi(core_mb, providers, suites))
    new_readme = replace_block(new_readme, "WHATS_NEW", render_whats_new(version, entries))
    new_readme = replace_block(new_readme, "DOWNLOADS", render_downloads(version, meta))
    new_readme = replace_block(new_readme, "BUILD_CMD", render_build_cmd(version))

    targets: list[tuple[pathlib.Path, str, str]] = [
        (meta_path, meta_path.read_text(encoding="utf-8") if meta_path.exists() else "", new_meta_text),
        (readme_path, old_readme, new_readme),
    ]

    for svg_name in ("hero-dark.svg", "hero-light.svg"):
        svg_path = root / "docs" / "assets" / svg_name
        if svg_path.exists():
            old_svg = svg_path.read_text(encoding="utf-8")
            new_svg = update_hero_svg(old_svg, version, core_mb, providers)
            targets.append((svg_path, old_svg, new_svg))

    changed = [p for p, old, new in targets if old != new]
    if check_only:
        if changed:
            print("OUT OF SYNC:", ", ".join(str(p.relative_to(root)) for p in changed), file=sys.stderr)
            return 1
        print(f"OK: README, release_meta.json, and Hero SVGs are in sync (v{version}, {providers} providers, {suites} suites).")
        return 0

    for p, old, new in targets:
        if old != new:
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(new, encoding="utf-8", newline="\n")
            print(f"Updated {p.relative_to(root)}")
    if not changed:
        print(f"Already in sync (v{version}).")
    return 0


def run_self_test() -> int:
    with tempfile.TemporaryDirectory() as tmp:
        r = pathlib.Path(tmp)
        (r / "src" / "translate").mkdir(parents=True)
        (r / "tests").mkdir(parents=True)
        (r / "docs" / "assets").mkdir(parents=True)

        (r / "CMakeLists.txt").write_text("project(WhitePin VERSION 1.2.3 LANGUAGES CXX)\n", encoding="utf-8")
        (r / "CHANGELOG.md").write_text(
            "# Log\n\n## v1.2.3 (2026-12-20)\n\n- **新功能**：测试热更新\n\n## v1.2.0 (2026-12-17)\n\n- 旧版本说明\n",
            encoding="utf-8",
        )
        (r / "src" / "translate" / "translator.cpp").write_text(
            'QVector<TranslateProviderPreset> providerPresets() {\n    return {\n'
            '        {QStringLiteral("a"),\n'
            '         QStringLiteral("A"),\n'
            '         {QStringLiteral("m1"), QStringLiteral("m2")}},\n'
            '        {QStringLiteral("b"),\n'
            '         QStringLiteral("B")},\n'
            '    };\n}\n',
            encoding="utf-8",
        )
        (r / "tests" / "test_core.cpp").write_text(
            'std::printf("ALL 30 WHITEPIN TEST SUITES PASSED.\\n");\n',
            encoding="utf-8",
        )
        (r / "docs" / "release_meta.json").write_text(
            json.dumps(
                {
                    "version": "1.2.3",
                    "release_date": "2026-12-20",
                    "win_core_mb": "1.25 MB",
                    "win_setup_size": "9.80 MB",
                    "win_portable_size": "11.5 MB",
                    "mac_dmg_size": "29.0 MB",
                    "mac_pkg_size": "26.0 MB",
                }
            ),
            encoding="utf-8",
        )
        svg_stub = (
            '<svg><text id="auto-hero-version">v0.0.0</text>'
            '<text id="auto-hero-core">0 MB</text>'
            '<text id="auto-hero-providers">0</text></svg>'
        )
        (r / "docs" / "assets" / "hero-dark.svg").write_text(svg_stub, encoding="utf-8")
        (r / "docs" / "assets" / "hero-light.svg").write_text(svg_stub, encoding="utf-8")
        (r / "README.md").write_text(
            "\n".join(
                f"<!-- AUTO:{n}:START -->\nold\n<!-- AUTO:{n}:END -->"
                for n in ("BADGES", "KPI", "WHATS_NEW", "DOWNLOADS", "BUILD_CMD")
            ),
            encoding="utf-8",
        )

        assert sync_repo(r) == 0
        assert sync_repo(r, check_only=True) == 0
        rm = (r / "README.md").read_text(encoding="utf-8")
        assert "v1.2.3" in rm and "测试热更新" in rm and "30 / 30 PASS" in rm and "2 家接口" in rm
        assert "9.80 MB" in rm and "26.0 MB" in rm and "v1.2.0" in rm
        assert "license-MIT" in rm
        hero = (r / "docs" / "assets" / "hero-dark.svg").read_text(encoding="utf-8")
        assert ">v1.2.3<" in hero and ">1.25 MB 核心<" in hero and ">2 翻译引擎<" in hero

        # Version bump must reset old release asset sizes to empty / 待上传
        (r / "CMakeLists.txt").write_text("project(WhitePin VERSION 1.3.0 LANGUAGES CXX)\n", encoding="utf-8")
        assert sync_repo(r) == 0
        rm2 = (r / "README.md").read_text(encoding="utf-8")
        assert "v1.3.0" in rm2 and "_待上传_" in rm2 and "9.80 MB" not in rm2
        assert sync_repo(r, check_only=True) == 0

    print("[PASS] sync_readme.py self-test")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Auto-sync WhitePin README and Hero SVGs.")
    parser.add_argument("--root", type=pathlib.Path, default=pathlib.Path(__file__).resolve().parent.parent)
    parser.add_argument("--fetch-release", action="store_true", help="Fetch latest asset sizes from GitHub Releases")
    parser.add_argument("--check", action="store_true", help="Exit 1 if any generated file is out of sync")
    parser.add_argument("--self-test", action="store_true", help="Run built-in unit tests in a temp directory")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()
    return sync_repo(args.root, fetch_release=args.fetch_release, check_only=args.check)


if __name__ == "__main__":
    raise SystemExit(main())
