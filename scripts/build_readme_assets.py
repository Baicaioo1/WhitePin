#!/usr/bin/env python3
"""Compose 3 crisp full-width (1760px) WhitePin README showcase PNGs from HiDPI UI dumps.

Run with a Python interpreter that has Pillow installed, e.g.:
    python scripts/build_readme_assets.py <ui_dump_dir>
"""

from __future__ import annotations

import pathlib
import sys
from PIL import Image, ImageDraw, ImageFilter, ImageFont


def load_font(size: int, bold: bool = False) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    candidates = (
        [
            r"C:\Windows\Fonts\msyhbd.ttc",
            r"C:\Windows\Fonts\msyh.ttc",
            "/System/Library/Fonts/PingFang.ttc",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
        ]
        if bold
        else [
            r"C:\Windows\Fonts\msyh.ttc",
            r"C:\Windows\Fonts\seguisb.ttf",
            "/System/Library/Fonts/PingFang.ttc",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        ]
    )
    for c in candidates:
        if pathlib.Path(c).exists():
            return ImageFont.truetype(c, size)
    return ImageFont.load_default()


def make_studio_canvas(w: int, h: int) -> Image.Image:
    base = Image.new("RGBA", (w, h), (13, 17, 23, 255))
    glow = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    gd.ellipse((-180, -220, 760, 560), fill=(66, 180, 255, 36))
    gd.ellipse((w - 720, h - 520, w + 220, h + 220), fill=(82, 92, 240, 38))
    glow = glow.filter(ImageFilter.GaussianBlur(110))
    return Image.alpha_composite(base, glow)


def draw_pill(
    canvas: Image.Image,
    x: int,
    y: int,
    text: str,
    font: ImageFont.ImageFont,
    fill: tuple[int, int, int, int],
    outline: tuple[int, int, int, int],
    text_color: tuple[int, int, int, int],
    pad_x: int = 18,
    height: int = 40,
    radius: int = 20,
    align_right: bool = False,
) -> int:
    # Alpha-composite onto RGBA canvas so translucent fills never drop alpha into neon/white RGB.
    tmp_draw = ImageDraw.Draw(canvas)
    tb = tmp_draw.textbbox((0, 0), text, font=font)
    tw = tb[2] - tb[0]
    th = tb[3] - tb[1]
    w = tw + pad_x * 2
    x1 = (x - w) if align_right else x
    y1 = y
    x2 = x1 + w
    y2 = y1 + height

    ov = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    od.rounded_rectangle((x1, y1, x2, y2), radius=radius, fill=fill, outline=outline, width=2)
    canvas.alpha_composite(ov)

    d = ImageDraw.Draw(canvas)
    ty = y1 + (height - th) // 2 - tb[1]
    d.text((x1 + pad_x, ty), text, font=font, fill=text_color)
    return w


def draw_card(
    canvas: Image.Image,
    box: tuple[int, int, int, int],
    label: str,
    label_font: ImageFont.ImageFont,
    sub: str = "",
    sub_font: ImageFont.ImageFont | None = None,
) -> None:
    x1, y1, x2, y2 = box
    radius = 20
    ov = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    od = ImageDraw.Draw(ov)
    od.rounded_rectangle(
        (x1, y1, x2, y2),
        radius=radius,
        fill=(22, 27, 36, 236),
        outline=(255, 255, 255, 30),
        width=2,
    )
    od.line((x1 + radius, y1 + 1, x2 - radius, y1 + 1), fill=(255, 255, 255, 42), width=1)
    canvas.alpha_composite(ov)

    d = ImageDraw.Draw(canvas)
    d.ellipse((x1 + 24, y1 + 25, x1 + 36, y1 + 37), fill=(66, 180, 255, 255))
    d.text((x1 + 48, y1 + 15), label, font=label_font, fill=(241, 245, 249, 255))
    if sub and sub_font is not None:
        tb = d.textbbox((0, 0), sub, font=sub_font)
        sw = tb[2] - tb[0]
        d.text((x2 - 24 - sw, y1 + 19), sub, font=sub_font, fill=(148, 163, 184, 255))


def paste_with_shadow(
    canvas: Image.Image,
    img: Image.Image,
    area: tuple[int, int, int, int],
    corner_radius: int = 14,
    allow_upscale: bool = True,
) -> None:
    ax1, ay1, ax2, ay2 = area
    aw, ah = ax2 - ax1, ay2 - ay1
    scale = min(aw / img.width, ah / img.height)
    if not allow_upscale:
        scale = min(1.0, scale)
    nw = max(1, int(round(img.width * scale)))
    nh = max(1, int(round(img.height * scale)))
    resized = img.convert("RGBA").resize((nw, nh), Image.Resampling.LANCZOS) if (nw != img.width or nh != img.height) else img.convert("RGBA")

    px = ax1 + (aw - nw) // 2
    py = ay1 + (ah - nh) // 2

    pad = 22
    sh = Image.new("RGBA", (nw + pad * 2, nh + pad * 2), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sh)
    sd.rounded_rectangle(
        (pad, pad + 6, pad + nw, pad + nh + 6),
        radius=corner_radius,
        fill=(0, 0, 0, 125),
    )
    sh = sh.filter(ImageFilter.GaussianBlur(11))
    canvas.alpha_composite(sh, (px - pad, py - pad))

    mask = Image.new("L", (nw, nh), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle((0, 0, nw - 1, nh - 1), radius=corner_radius, fill=255)
    canvas.paste(resized, (px, py), mask)

    b_ov = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    bd = ImageDraw.Draw(b_ov)
    bd.rounded_rectangle(
        (px, py, px + nw - 1, py + nh - 1),
        radius=corner_radius,
        outline=(255, 255, 255, 38),
        width=2,
    )
    canvas.alpha_composite(b_ov)


def build_capture_translate_showcase(dump_dir: pathlib.Path, out_path: pathlib.Path) -> None:
    canvas = make_studio_canvas(1760, 940)
    f_title = load_font(34, bold=True)
    f_card = load_font(24, bold=True)
    f_sub = load_font(19, bold=False)
    f_chip = load_font(20, bold=False)

    d = ImageDraw.Draw(canvas)
    d.text((40, 28), "实机界面 · 智能标注工具栏、美化序号与选区原位翻译", font=f_title, fill=(248, 250, 252, 255))
    draw_pill(
        canvas,
        1720,
        30,
        "Qt 6 Widgets · 超清实机渲染",
        f_sub,
        fill=(14, 165, 233, 62),
        outline=(56, 189, 248, 160),
        text_color=(186, 230, 253, 255),
        pad_x=20,
        height=42,
        radius=21,
        align_right=True,
    )

    tb_img = Image.open(dump_dir / "capture_toolbar_preview.png")
    nb_img = Image.open(dump_dir / "number_badge_preview.png")
    ov_img = Image.open(dump_dir / "overlay_translate_preview.png")

    # Row 1: Generous toolbar card + crisp number badge card
    draw_card(canvas, (40, 98, 1280, 382), "悬浮标注工具栏 & 自适应二级参数栏", f_card, "1Capture 磨砂玻璃风格", f_sub)
    paste_with_shadow(canvas, tb_img, (64, 166, 1256, 358), corner_radius=14, allow_upscale=False)

    draw_card(canvas, (1304, 98, 1720, 382), "渐变胶囊序号", f_card, "自动递增", f_sub)
    paste_with_shadow(canvas, nb_img, (1326, 164, 1698, 360), corner_radius=14, allow_upscale=False)

    # Row 2: Full-width 1:1 EXACT overlay translation comparison (1544x320 untouched!)
    draw_card(
        canvas,
        (40, 408, 1720, 902),
        "选区内原位覆盖翻译",
        f_card,
        "左：原始英文截图   |   右：译文原位贴合（按 Tab 瞬切原文 / 译文）",
        f_sub,
    )
    paste_with_shadow(canvas, ov_img, (64, 488, 1696, 810), corner_radius=12, allow_upscale=False)

    chips = [
        "仅覆盖识别到的文字区域",
        "自适应原文字号与背景色",
        "离线 WinRT / Vision OCR",
        "按 Shift + T 唤出独立对照弹窗",
    ]
    cx = 68
    for text in chips:
        cw = draw_pill(
            canvas,
            cx,
            828,
            text,
            f_chip,
            fill=(30, 41, 59, 240),
            outline=(71, 85, 105, 200),
            text_color=(226, 232, 240, 255),
            pad_x=22,
            height=46,
            radius=12,
        )
        cx += cw + 18

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_path, optimize=True)


def build_settings_showcase(dump_dir: pathlib.Path, out_path: pathlib.Path) -> None:
    canvas = make_studio_canvas(1760, 1340)
    f_title = load_font(34, bold=True)
    f_card = load_font(24, bold=True)
    f_sub = load_font(19, bold=False)

    d = ImageDraw.Draw(canvas)
    d.text((40, 28), "实机界面 · macOS 风格偏好设置与 16 家翻译引擎", font=f_title, fill=(248, 250, 252, 255))
    draw_pill(
        canvas,
        1720,
        30,
        "免费 Google · Gemini · OpenAI · Claude · DeepSeek",
        f_sub,
        fill=(14, 165, 233, 62),
        outline=(56, 189, 248, 160),
        text_color=(186, 230, 253, 255),
        pad_x=20,
        height=42,
        radius=21,
        align_right=True,
    )

    st_img = Image.open(dump_dir / "settings_page_1_top.png")
    draw_card(
        canvas,
        (40, 98, 1720, 1300),
        "偏好设置 · 翻译引擎与模型高级参数",
        f_card,
        "无白边深色原生表单 · 支持自定义提示词与接口参数",
        f_sub,
    )
    paste_with_shadow(canvas, st_img, (68, 164, 1692, 1272), corner_radius=16, allow_upscale=False)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_path, optimize=True)


def build_updater_popup_showcase(dump_dir: pathlib.Path, out_path: pathlib.Path) -> None:
    canvas = make_studio_canvas(1760, 1060)
    f_title = load_font(34, bold=True)
    f_card = load_font(24, bold=True)
    f_sub = load_font(19, bold=False)
    f_chip = load_font(20, bold=False)

    d = ImageDraw.Draw(canvas)
    d.text((40, 28), "实机界面 · 应用内热更新中心与独立对照翻译弹窗", font=f_title, fill=(248, 250, 252, 255))
    draw_pill(
        canvas,
        1720,
        30,
        "一键下载替换重启 · 零打扰",
        f_sub,
        fill=(22, 163, 74, 225),
        outline=(74, 222, 128, 170),
        text_color=(255, 255, 255, 255),
        pad_x=20,
        height=42,
        radius=21,
        align_right=True,
    )

    up_img = Image.open(dump_dir / "update_dialog_preview.png")
    pp_img = Image.open(dump_dir / "translate_popup_preview.png")

    # Left: UpdateDialog (1500x1560 -> crisp ~820x853)
    draw_card(canvas, (40, 98, 932, 1020), "应用内热更新中心", f_card, "自动检查 / 不提示双向同步", f_sub)
    paste_with_shadow(canvas, up_img, (64, 162, 908, 996), corner_radius=16, allow_upscale=False)

    # Right: Compact TranslatePopup (1320x1080 -> crisp ~710x581) + concise feature chips below
    draw_card(canvas, (956, 98, 1720, 1020), "独立对照翻译弹窗", f_card, "Shift + T 随时唤出", f_sub)
    paste_with_shadow(canvas, pp_img, (982, 178, 1694, 790), corner_radius=16, allow_upscale=False)

    chips = [
        "支持原地重新翻译 (Ctrl+Enter)",
        "一键贴图译文 / 复制结果",
        "自动继承系统代理",
    ]
    cy = 816
    for text in chips:
        draw_pill(
            canvas,
            994,
            cy,
            text,
            f_chip,
            fill=(30, 41, 59, 240),
            outline=(71, 85, 105, 200),
            text_color=(226, 232, 240, 255),
            pad_x=22,
            height=46,
            radius=12,
        )
        cy += 58

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_path, optimize=True)


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: build_readme_assets.py <ui_dump_dir>", file=sys.stderr)
        return 2
    dump_dir = pathlib.Path(sys.argv[1])
    out_dir = pathlib.Path(__file__).resolve().parent.parent / "docs" / "assets"
    old_combo = out_dir / "showcase-settings-updater.png"
    if old_combo.exists():
        old_combo.unlink()

    build_capture_translate_showcase(dump_dir, out_dir / "showcase-capture-translate.png")
    build_settings_showcase(dump_dir, out_dir / "showcase-settings.png")
    build_updater_popup_showcase(dump_dir, out_dir / "showcase-updater-popup.png")
    for p in sorted(out_dir.glob("showcase-*.png")):
        im = Image.open(p)
        print(f"Wrote {p.name}: {im.width}x{im.height} ({p.stat().st_size // 1024} KB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
