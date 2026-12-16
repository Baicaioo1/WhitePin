"""Generate WhiteSee-matched continuous-squircle WhitePin icons (.png & .ico)."""

from __future__ import annotations

import argparse
from pathlib import Path
import sys
import numpy as np
from PIL import Image, ImageDraw


TILE_RGB = np.array([252.0, 252.0, 252.0], dtype=np.float32)  # #FCFCFC (WhiteSee)
RIM_RGB = (236, 238, 242, 255)  # #ECEEF2 ultra-faint 1px inner border
TILE_RATIO = 0.828125  # 212 / 256 -> matches WhiteSee app_icon_256.png
CORNER_RADIUS_RATIO = 0.197  # ~41.8 / 212 -> matches WhiteSee corner curvature to < 0.7 px


def build_squircle_mask(size: int, tile_ratio: float = TILE_RATIO) -> Image.Image:
    """Create 4x-supersampled WhiteSee-matched rounded-square tile mask."""
    ss = size * 4
    margin = (ss * (1.0 - tile_ratio)) * 0.5
    tile_w = ss * tile_ratio
    rad = tile_w * CORNER_RADIUS_RATIO
    mask_ss = Image.new("L", (ss, ss), 0)
    draw = ImageDraw.Draw(mask_ss)
    draw.rounded_rectangle(
        [int(round(margin)), int(round(margin)), int(round(ss - margin - 1)), int(round(ss - margin - 1))],
        radius=int(round(rad)),
        fill=255,
    )
    return mask_ss.resize((size, size), Image.Resampling.LANCZOS)


def normalize_to_fcfcfc_tile(src_img: Image.Image, target_size: int = 1024) -> Image.Image:
    """Normalize flat near-white backdrop of raster illustration to exact #FCFCFC and apply squircle."""
    rgba = src_img.convert("RGBA")
    arr = np.asarray(rgba, dtype=np.float32).copy()
    rgb = arr[:, :, :3]

    # Sample border margin to measure backdrop tint
    h, w = rgb.shape[:2]
    margin = max(8, min(h, w) // 24)
    border_pixels = np.concatenate(
        [
            rgb[:margin, :, :].reshape(-1, 3),
            rgb[-margin:, :, :].reshape(-1, 3),
            rgb[:, :margin, :].reshape(-1, 3),
            rgb[:, -margin:, :].reshape(-1, 3),
        ],
        axis=0,
    )
    bg_rgb = np.median(border_pixels, axis=0)

    # Detect subject bounding box using perceptual distance from backdrop + chroma
    diff = np.linalg.norm(rgb - bg_rgb[None, None, :], axis=2)
    chroma = np.max(rgb, axis=2) - np.min(rgb, axis=2)
    fg_mask = (diff > 10.0) | (chroma > 14.0)

    # Gently pull near-background pixels smoothly toward exact #FCFCFC while keeping soft shadows intact
    # Only pixels very close to bg_rgb (< 8.0 Euclidean) and low chroma get snapped/feathered to #FCFCFC
    bg_blend = np.clip((diff - 2.0) / 8.0, 0.0, 1.0)
    low_chroma = chroma < 8.0
    bg_blend = np.where(low_chroma, bg_blend, 1.0)
    rgb = rgb * bg_blend[:, :, None] + TILE_RGB[None, None, :] * (1.0 - bg_blend[:, :, None])
    arr[:, :, :3] = np.clip(rgb, 0.0, 255.0)
    arr[:, :, 3] = 255.0
    cleaned = Image.fromarray(arr.astype(np.uint8), mode="RGBA")

    # Center and scale foreground strictly so it fits nicely inside ~64% of the white tile
    ys, xs = np.where(fg_mask)
    canvas = Image.new("RGBA", (target_size, target_size), (252, 252, 252, 255))
    if len(xs) > 100 and len(ys) > 100:
        x0, x1 = int(xs.min()), int(xs.max()) + 1
        y0, y1 = int(ys.min()), int(ys.max()) + 1
        pad = max(6, int(max(x1 - x0, y1 - y0) * 0.04))
        x0 = max(0, x0 - pad)
        y0 = max(0, y0 - pad)
        x1 = min(w, x1 + pad)
        y1 = min(h, y1 + pad)
        crop = cleaned.crop((x0, y0, x1, y1))

        # Target motif occupies ~63% of canvas (= ~76% of the 82.8% white tile, crisp at 32px)
        max_dim = int(round(target_size * 0.63))
        scale = min(max_dim / crop.width, max_dim / crop.height)
        nw = max(1, int(round(crop.width * scale)))
        nh = max(1, int(round(crop.height * scale)))
        resized = crop.resize((nw, nh), Image.Resampling.LANCZOS)
        ox = (target_size - nw) // 2 + int(round(target_size * 0.011))
        oy = (target_size - nh) // 2 - int(round(target_size * 0.008))
        canvas.alpha_composite(resized, (ox, oy))
    else:
        canvas = cleaned.resize((target_size, target_size), Image.Resampling.LANCZOS)

    # Apply exact WhiteSee-matched rounded-square alpha mask + ultra-faint inner rim
    mask = build_squircle_mask(target_size)
    out = Image.new("RGBA", (target_size, target_size), (0, 0, 0, 0))
    out.paste(canvas, (0, 0), mask)

    # Faint 1px-equivalent hairline edge (4px on 1024 -> 1px on 256) matching WhiteSee
    rim_mask = build_squircle_mask(target_size, tile_ratio=TILE_RATIO)
    inner_ratio = TILE_RATIO - (2.0 / target_size)
    inner_mask = build_squircle_mask(target_size, tile_ratio=inner_ratio)
    rim_ring = np.clip(
        np.asarray(rim_mask, dtype=np.int16) - np.asarray(inner_mask, dtype=np.int16),
        0,
        255,
    ).astype(np.uint8)
    rim_layer = Image.new("RGBA", (target_size, target_size), (236, 238, 242, 0))
    rim_arr = np.asarray(rim_layer, dtype=np.uint8).copy()
    rim_arr[:, :, 3] = (rim_ring.astype(np.float32) * 0.65).astype(np.uint8)
    out = Image.alpha_composite(out, Image.fromarray(rim_arr, mode="RGBA"))
    return out


def save_outputs(master_1024: Image.Image, res_dir: Path, compare_path: Path | None = None) -> None:
    res_dir.mkdir(parents=True, exist_ok=True)
    out_1024 = res_dir / "app_icon_1024.png"
    out_256 = res_dir / "app_icon.png"
    out_ico = res_dir / "app_icon.ico"

    master_1024.save(out_1024, format="PNG")
    icon_256 = master_1024.resize((256, 256), Image.Resampling.LANCZOS)
    icon_256.save(out_256, format="PNG")

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico_imgs = [master_1024.resize((sz, sz), Image.Resampling.LANCZOS) for sz in ico_sizes]
    ico_imgs[-1].save(
        out_ico,
        format="ICO",
        sizes=[(sz, sz) for sz in ico_sizes],
        append_images=ico_imgs[:-1],
    )
    print(f"Generated {out_1024}, {out_256}, and {out_ico} ({out_ico.stat().st_size} bytes)")

    if compare_path is not None:
        whitesee_path = Path(__file__).resolve().parent.parent.parent / "WhiteSee" / "_internal" / "assets" / "app_icon_256.png"
        if whitesee_path.exists():
            ws = Image.open(whitesee_path).convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
            sheet = Image.new("RGBA", (720, 620), (20, 21, 26, 255))
            d = ImageDraw.Draw(sheet)
            # Bottom half light backdrop (#F0F2F5)
            d.rectangle([0, 310, 720, 620], fill=(240, 242, 245, 255))
            # Dark row: 256px + 32px WhiteSee vs WhitePin
            sheet.alpha_composite(ws, (40, 27))
            sheet.alpha_composite(ws.resize((32, 32), Image.Resampling.LANCZOS), (312, 139))
            sheet.alpha_composite(icon_256, (380, 27))
            sheet.alpha_composite(icon_256.resize((32, 32), Image.Resampling.LANCZOS), (652, 139))
            # Light row: 256px + 32px WhiteSee vs WhitePin
            sheet.alpha_composite(ws, (40, 337))
            sheet.alpha_composite(ws.resize((32, 32), Image.Resampling.LANCZOS), (312, 449))
            sheet.alpha_composite(icon_256, (380, 337))
            sheet.alpha_composite(icon_256.resize((32, 32), Image.Resampling.LANCZOS), (652, 449))
            compare_path.parent.mkdir(parents=True, exist_ok=True)
            sheet.save(compare_path, format="PNG")
            print(f"Generated side-by-side comparison {compare_path}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, default=None, help="Source pushpin raster image on #FCFCFC")
    parser.add_argument("--compare", type=Path, default=None, help="Optional side-by-side comparison PNG path")
    args = parser.parse_args()

    res_dir = Path(__file__).resolve().parent.parent / "resources"
    if args.source is not None:
        src = Image.open(args.source)
        master = normalize_to_fcfcfc_tile(src, 1024)
    else:
        existing_1024 = res_dir / "app_icon_1024.png"
        if not existing_1024.exists():
            print("Provide --source or ensure resources/app_icon_1024.png exists", file=sys.stderr)
            return 1
        master = Image.open(existing_1024).convert("RGBA").resize((1024, 1024), Image.Resampling.LANCZOS)

    save_outputs(master, res_dir, args.compare)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
