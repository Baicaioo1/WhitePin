#!/usr/bin/env python3
"""Compose WhitePin README showcase PNGs from raw UI dumps produced by whitepin_tests.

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
    gd.ellipse((-120, -160, 620, 460), fill=(66, 180, 255, 36))
    gd.ellipse((w - 580, h - 420, w + 180, h + 180), fill=(82, 92, 240, 38))
    glow = glow.filter(ImageFilter.GaussianBlur(95))
    return Image.alpha_composite(base, glow)


def draw_card(
    canvas: Image.Image,
    box: tuple[int, int, int, int],
    label: str,
    label_font: ImageFont.ImageFont,
    sub: str = "",
    sub_font: ImageFont.ImageFont | None = None,
) -> None:
    x1, y1, x2, y2 = box
    radius = 16
    overlay = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    od = ImageDraw.Draw(overlay)
    od.rounded_rectangle(
        (x1, y1, x2, y2),
        radius=radius,
        fill=(22, 27, 36, 232),
        outline=(255, 255, 255, 26),
        width=1,
    )
    # Subtle top highlight edge
    od.line((x1 + radius, y1 + 1, x2 - radius, y1 + 1), fill=(255, 255, 255, 38), width=1)
    canvas.alpha_composite(overlay)

    d = ImageDraw.Draw(canvas)
    # Tiny accent dot
    d.ellipse((x1 + 18, y1 + 19, x1 + 26, y1 + 27), fill=(66, 180, 255, 255))
    d.text((x1 + 34, y1 + 13), label, font=label_font, fill=(230, 237, 246, 255))
    if sub and sub_font is not None:
        bbox = d.textbbox((0, 0), sub, font=sub_font)
        sw = bbox[2] - bbox[0]
        d.text((x2 - 18 - sw, y1 + 15), sub, font=sub_font, fill=(139, 148, 158, 255))


def paste_with_shadow(
    canvas: Image.Image,
    img: Image.Image,
    area: tuple[int, int, int, int],
    corner_radius: int = 10,
) -> None:
    ax1, ay1, ax2, ay2 = area
    aw, ah = ax2 - ax1, ay2 - ay1
    scale = min(aw / img.width, ah / img.height)
    nw = max(1, int(round(img.width * scale)))
    nh = max(1, int(round(img.height * scale)))
    resized = img.convert("RGBA").resize((nw, nh), Image.Resampling.LANCZOS)

    px = ax1 + (aw - nw) // 2
    py = ay1 + (ah - nh) // 2

    # Soft drop shadow
    pad = 18
    sh = Image.new("RGBA", (nw + pad * 2, nh + pad * 2), (0, 0, 0, 0))
    sd = ImageDraw.Draw(sh)
    sd.rounded_rectangle(
        (pad, pad + 5, pad + nw, pad + nh + 5),
        radius=corner_radius,
        fill=(0, 0, 0, 115),
    )
    sh = sh.filter(ImageFilter.GaussianBlur(9))
    canvas.alpha_composite(sh, (px - pad, py - pad))

    # Rounded mask
    mask = Image.new("L", (nw, nh), 0)
    md = ImageDraw.Draw(mask)
    md.rounded_rectangle((0, 0, nw - 1, nh - 1), radius=corner_radius, fill=255)
    canvas.paste(resized, (px, py), mask)

    # Crisp 1px border around screenshot
    b_ov = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    bd = ImageDraw.Draw(b_ov)
    bd.rounded_rectangle(
        (px, py, px + nw - 1, py + nh - 1),
        radius=corner_radius,
        outline=(255, 255, 255, 34),
        width=1,
    )
    canvas.alpha_composite(b_ov)


def draw_pill(
    canvas: Image.Image,
    x: int,
    y: int,
    text: str,
    font: ImageFont.ImageFont,
    fill: tuple[int, int, int, int],
    outline: tuple[int, int, int, int],
    text_color: tuple[int, int, int, int],
    pad_x: int = 12,
    height: int = 28,
    radius: int = 14,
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
    od.rounded_rectangle((x1, y1, x2, y2), radius=radius, fill=fill, outline=outline, width=1)
    canvas.alpha_composite(ov)

    d = ImageDraw.Draw(canvas)
    ty = y1 + (height - th) // 2 - tb[1]
    d.text((x1 + pad_x, ty), text, font=font, fill=text_color)
    return w


def build_capture_translate_showcase(dump_dir: pathlib.Path, out_path: pathlib.Path) -> None:
    canvas = make_studio_canvas(1440, 680)
    f_title = load_font(22, bold=True)
    f_card = load_font(15, bold=True)
    f_sub = load_font(12, bold=False)

    d = ImageDraw.Draw(canvas)
    d.text((40, 26), "实机界面 · 智能标注工具栏、美化序号与原位 / 弹窗翻译", font=f_title, fill=(242, 246, 252, 255))
    draw_pill(
        canvas,
        1400,
        27,
        "Qt 6 Widgets 原生渲染",
        f_sub,
        fill=(14, 165, 233, 52),
        outline=(56, 189, 248, 130),
        text_color=(186, 230, 253, 255),
        align_right=True,
    )

    tb_img = Image.open(dump_dir / "capture_toolbar_preview.png")
    nb_img = Image.open(dump_dir / "number_badge_preview.png")
    ov_img = Image.open(dump_dir / "overlay_translate_preview.png")
    pp_img = Image.open(dump_dir / "translate_popup_preview.png")

    # Row 1: Toolbar + Number badge
    draw_card(canvas, (40, 78, 944, 268), "悬浮标注工具栏 & 自适应二级参数栏", f_card, "1Capture 半透明磨砂风格", f_sub)
    paste_with_shadow(canvas, tb_img, (60, 126, 924, 252), corner_radius=12)

    draw_card(canvas, (968, 78, 1400, 268), "渐变胶囊序号标注", f_card, "自动递增 · 多色渐变", f_sub)
    paste_with_shadow(canvas, nb_img, (988, 126, 1380, 252), corner_radius=12)

    # Row 2: Wider Card 4 so popup UI text stays crisp and readable
    draw_card(canvas, (40, 292, 836, 650), "选区内原位覆盖翻译", f_card, "左：原文截图  |  右：译文原位贴合（Tab 切换）", f_sub)
    paste_with_shadow(canvas, ov_img, (60, 356, 816, 540), corner_radius=10)

    chips = [
        "仅覆盖识别文字区域",
        "自适应原字号与底色",
        "Shift + T 独立弹窗",
        "WinRT / Vision 离线 OCR",
    ]
    cx = 64
    for text in chips:
        cw = draw_pill(
            canvas,
            cx,
            584,
            text,
            f_sub,
            fill=(30, 41, 59, 235),
            outline=(71, 85, 105, 190),
            text_color=(226, 232, 240, 255),
            pad_x=13,
            height=30,
            radius=8,
        )
        cx += cw + 12

    draw_card(canvas, (860, 292, 1400, 650), "独立对照翻译弹窗", f_card, "Shift + T · 多引擎互译", f_sub)
    paste_with_shadow(canvas, pp_img, (880, 338, 1380, 636), corner_radius=12)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_path, optimize=True)


def build_settings_updater_showcase(dump_dir: pathlib.Path, out_path: pathlib.Path) -> None:
    canvas = make_studio_canvas(1440, 680)
    f_title = load_font(22, bold=True)
    f_card = load_font(15, bold=True)
    f_sub = load_font(12, bold=False)

    d = ImageDraw.Draw(canvas)
    d.text((40, 26), "实机界面 · macOS 风格偏好设置与双端应用内热更新", font=f_title, fill=(242, 246, 252, 255))
    draw_pill(
        canvas,
        1400,
        27,
        "16 家引擎 · 一键替换重启",
        f_sub,
        fill=(22, 163, 74, 215),
        outline=(74, 222, 128, 150),
        text_color=(255, 255, 255, 255),
        align_right=True,
    )

    st_img = Image.open(dump_dir / "settings_page_1_top.png")
    up_img = Image.open(dump_dir / "update_dialog_preview.png")

    draw_card(canvas, (40, 78, 864, 650), "偏好设置 · 16 家翻译接口与高级参数", f_card, "免费 Google · Gemini · OpenAI · Claude · DeepSeek", f_sub)
    paste_with_shadow(canvas, st_img, (60, 126, 844, 632), corner_radius=12)

    draw_card(canvas, (888, 78, 1400, 650), "应用内热更新中心", f_card, "自动检查 / 不提示双向同步", f_sub)
    paste_with_shadow(canvas, up_img, (908, 126, 1380, 632), corner_radius=12)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.convert("RGB").save(out_path, optimize=True)


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: build_readme_assets.py <ui_dump_dir>", file=sys.stderr)
        return 2
    dump_dir = pathlib.Path(sys.argv[1])
    out_dir = pathlib.Path(__file__).resolve().parent.parent / "docs" / "assets"
    build_capture_translate_showcase(dump_dir, out_dir / "showcase-capture-translate.png")
    build_settings_updater_showcase(dump_dir, out_dir / "showcase-settings-updater.png")
    for p in sorted(out_dir.glob("showcase-*.png")):
        im = Image.open(p)
        print(f"Wrote {p.name}: {im.width}x{im.height} ({p.stat().st_size // 1024} KB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
