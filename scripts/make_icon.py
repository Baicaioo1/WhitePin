"""Generate WhiteDesk-matched blue-background WhitePin icons (.png & .ico)."""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
import numpy as np
from PIL import Image, ImageDraw


def clamp01(arr: np.ndarray | float) -> np.ndarray | float:
    return np.clip(arr, 0.0, 1.0)


def sd_round_rect(
    px: np.ndarray,
    py: np.ndarray,
    cx: float,
    cy: float,
    hx: float,
    hy: float,
    r: float,
) -> np.ndarray:
    dx = np.abs(px - cx) - (hx - r)
    dy = np.abs(py - cy) - (hy - r)
    outer = np.hypot(np.maximum(dx, 0.0), np.maximum(dy, 0.0))
    inner = np.minimum(np.maximum(dx, dy), 0.0)
    return outer + inner - r


def sd_capsule(
    px: np.ndarray,
    py: np.ndarray,
    ax: float,
    ay: float,
    bx: float,
    by: float,
    r: float,
) -> np.ndarray:
    pax = px - ax
    pay = py - ay
    bax = bx - ax
    bay = by - ay
    denom = bax * bax + bay * bay
    h = clamp01((pax * bax + pay * bay) / denom) if denom > 0.0 else 0.0
    return np.hypot(pax - bax * h, pay - bay * h) - r


def sd_sym_tapered_y(
    px: np.ndarray,
    py: np.ndarray,
    y0: float,
    w0: float,
    y1: float,
    w1: float,
    r: float = 0.0,
) -> np.ndarray:
    """SDF to symmetric vertical trapezoid centered on x=0 from (y0, w0) to (y1, w1)."""
    lo = min(y0, y1)
    hi = max(y0, y1)
    if y1 < y0:
        w0, w1 = w1, w0
    # Signed distance to 4-vertex polygon via segment distance + inside test
    # Here x >= 0 due to symmetry
    ax = np.abs(px)
    h = max(1e-5, hi - lo)
    t = clamp01((py - lo) / h)
    # Closest point on slanted side (w0, lo) -> (w1, hi)
    ex = w1 - w0
    ey = hi - lo
    wx = ax - w0
    wy = py - lo
    s_proj = clamp01((wx * ex + wy * ey) / (ex * ex + ey * ey))
    dx_edge = wx - ex * s_proj
    dy_edge = wy - ey * s_proj
    d_side = np.hypot(dx_edge, dy_edge)

    # Top and bottom caps
    d_top = np.hypot(np.maximum(ax - w1, 0.0), py - hi)
    d_bot = np.hypot(np.maximum(ax - w0, 0.0), py - lo)
    d_unsigned = np.minimum(d_side, np.minimum(d_top, d_bot))

    w_at_y = w0 + ex * t
    inside = (py >= lo) & (py <= hi) & (ax <= w_at_y)
    return np.where(inside, -d_unsigned, d_unsigned) - r


def smin(a: np.ndarray, b: np.ndarray, k: float) -> np.ndarray:
    if k <= 0.0:
        return np.minimum(a, b)
    h = clamp01(0.5 + 0.5 * (b - a) / k)
    return b * (1.0 - h) + a * h - k * h * (1.0 - h)


def sd_uneven_capsule(
    px: np.ndarray,
    py: np.ndarray,
    y0: float,
    r0: float,
    y1: float,
    r1: float,
) -> np.ndarray:
    """2D exact SDF for a vertical tapered capsule from (0, y0, r0) to (0, y1, r1)."""
    ax = np.abs(px)
    h = y1 - y0
    if abs(h) < 1e-6:
        return np.hypot(ax, py - y0) - max(r0, r1)
    qy = py - y0
    b = (r0 - r1) / h
    a = np.sqrt(max(1e-6, 1.0 - b * b))
    k = ax * (-b) + qy * a
    d = np.where(
        k < 0.0,
        np.hypot(ax, qy) - r0,
        np.where(
            k > a * h,
            np.hypot(ax, qy - h) - r1,
            ax * a + qy * b - r0,
        ),
    )
    return d


def sd_pushpin(fx: np.ndarray, fy: np.ndarray, u: float) -> np.ndarray:
    """Clean Apple SF-Symbol pin.fill-style 45-degree geometric pushpin SDF."""
    # Needle tip at (78u, 176u), crown rising 45 degrees toward (198u, 56u); length L ~ 168u
    tip_x = 78.0 * u
    tip_y = 176.0 * u
    inv_sqrt2 = 0.7071067811865476
    dx = fx - tip_x
    dy = fy - tip_y
    # lu: distance from needle tip along 45-degree axis toward crown (0..168u); lv: symmetric width
    lu = (dx - dy) * inv_sqrt2
    lv = (dx + dy) * inv_sqrt2

    L = 168.0 * u
    # 1. Needle (0.00L .. 0.38L): crisp tapered capsule with fine 2.0u rounded point
    d_needle = sd_uneven_capsule(lv, lu, y0=2.0 * u, r0=1.9 * u, y1=0.39 * L, r1=7.2 * u)

    # 2. Sleek flared collar pill (center 0.425L, 80u x 19u, clean rounded corners r=7.6u)
    d_collar = sd_round_rect(lv, lu, 0.0, 0.425 * L, 40.0 * u, 9.6 * u, 7.6 * u)

    # 3. Slim tapered neck connecting collar & crown smoothly (0.44L .. 0.90L)
    d_neck = sd_sym_tapered_y(lv, lu, y0=0.45 * L, w0=23.5 * u, y1=0.88 * L, w1=15.0 * u, r=1.5 * u)

    # 4. Refined slim capsule crown bar (center 0.935L, 62u x 18.4u, r=7.4u)
    d_crown = sd_round_rect(lv, lu, 0.0, 0.935 * L, 31.0 * u, 9.2 * u, 7.4 * u)

    # Smooth concave fillets between neck <-> collar and neck <-> crown (eliminates notched corners)
    upper = smin(d_crown, d_neck, 6.5 * u)
    upper = smin(upper, d_collar, 6.0 * u)
    return np.minimum(upper, d_needle)


def render_icon_rgba(size: int) -> Image.Image:
    """Render WhiteDesk-matched 92.2% blue-gradient squircle + frosted card + pure-white pushpin."""
    s = float(size)
    u = s / 256.0
    aa = max(0.65, 0.85 * (64.0 / max(size, 64)))

    pad = 10.0 * u if size >= 32 else 4.0 * u
    box = s - 2.0 * pad
    cx, cy = s * 0.5, s * 0.5
    hx, hy = box * 0.5, box * 0.5
    rad = box * 0.235

    ys = np.arange(size, dtype=np.float32)[:, None] + 0.5
    xs = np.arange(size, dtype=np.float32)[None, :] + 0.5
    gy = clamp01((ys - pad) / max(1.0, box))
    gx = clamp01((xs - pad) / max(1.0, box))

    d_bg = sd_round_rect(xs, ys, cx, cy, hx, hy, rad)
    bg_cov = clamp01(0.5 - d_bg / aa)

    # Identical WhiteDesk diagonal sky-cyan -> royal cobalt gradient + specular glow & rim
    t = clamp01(0.65 * gy + 0.35 * gx)
    glow = np.maximum(0.0, 1.0 - np.hypot((gx - 0.32) * 1.1, (gy - 0.15) * 1.4)) * 0.22
    br = clamp01((12.0 + t * 82.0) / 255.0 + glow)
    bg = clamp01((148.0 - t * 66.0) / 255.0 + glow * 0.85)
    bb = clamp01((255.0 - t * 18.0) / 255.0 + glow * 0.5)

    rim = clamp01(1.0 - np.abs(d_bg + 1.5 * u) / max(1.0, 1.5 * u)) * (1.0 - gy * 0.7) * 0.22
    br = clamp01(br + rim)
    bg = clamp01(bg + rim)
    bb = clamp01(bb + rim)

    # Back layer: WhiteDesk-matched translucent frosted screenshot card (48..164, 102..198)
    card_cx, card_cy = 106.0 * u, 150.0 * u
    card_hx, card_hy, card_r = 58.0 * u, 48.0 * u, 18.0 * u
    d_card = sd_round_rect(xs, ys, card_cx, card_cy, card_hx, card_hy, card_r)
    card_fill = clamp01(0.5 - d_card / aa) * 0.24
    card_ring = clamp01(((2.6 * u) - np.abs(d_card)) / max(1.0, 1.2 * u)) * 0.68
    back_alpha = np.maximum(card_fill, card_ring)

    # Clean halo cutout behind hero pushpin for crisp depth separation
    d_pin = sd_pushpin(xs, ys, u)
    cut_band = 5.5 * u if size >= 32 else 3.0 * u
    cut = clamp01((d_pin + 1.5 * u) / max(1.0, cut_band))
    back_alpha = back_alpha * cut

    # Soft diffused deep-blue drop shadow beneath pushpin (offset dy = +6u)
    d_pin_shad = sd_pushpin(xs, ys - 6.0 * u, u)
    sh = clamp01(1.0 - np.maximum(0.0, d_pin_shad) / max(1.0, 12.0 * u))
    sh = (sh * sh) * 0.29
    br = br * (1.0 - sh)
    bg = bg * (1.0 - sh)
    bb = bb * (1.0 - sh)

    # Solid pure-white hero pushpin
    pin_cov = clamp01(0.5 - d_pin / aa)

    fg = np.maximum(back_alpha, pin_cov)
    r = br * (1.0 - fg) + 1.0 * fg
    g = bg * (1.0 - fg) + 1.0 * fg
    b = bb * (1.0 - fg) + 1.0 * fg

    rgba = np.empty((size, size, 4), dtype=np.uint8)
    rgba[:, :, 0] = (clamp01(r) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 1] = (clamp01(g) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 2] = (clamp01(b) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 3] = (clamp01(bg_cov) * 255.0 + 0.5).astype(np.uint8)
    return Image.fromarray(rgba, mode="RGBA")


def render_supersampled(size: int) -> Image.Image:
    if size >= 128:
        return render_icon_rgba(size * 2).resize((size, size), Image.Resampling.LANCZOS)
    return render_icon_rgba(size)


def save_outputs(res_dir: Path, compare_path: Path | None = None) -> None:
    res_dir.mkdir(parents=True, exist_ok=True)
    out_1024 = res_dir / "app_icon_1024.png"
    out_256 = res_dir / "app_icon.png"
    out_ico = res_dir / "app_icon.ico"

    icon_1024 = render_icon_rgba(1024)
    icon_1024.save(out_1024, format="PNG")
    icon_256 = render_supersampled(256)
    icon_256.save(out_256, format="PNG")

    ico_sizes = [16, 24, 32, 48, 64, 128, 256]
    ico_imgs = [render_supersampled(sz) for sz in ico_sizes]

    # Write Win32-compatible ICO with classic 32-bit BGRA BMP entries for <=64px and PNG for >=128px
    entries: list[tuple[int, bytes]] = []
    for sz, img in zip(ico_sizes, ico_imgs):
        if sz >= 128:
            from io import BytesIO
            bio = BytesIO()
            img.save(bio, format="PNG")
            entries.append((sz, bio.getvalue()))
        else:
            arr = np.asarray(img, dtype=np.uint8)
            bih = struct.pack("<IIIHHIIIIII", 40, sz, sz * 2, 1, 32, 0, sz * sz * 4, 0, 0, 0, 0)
            flip = arr[::-1, :, :]
            bgra = np.empty_like(flip)
            bgra[:, :, 0] = flip[:, :, 2]
            bgra[:, :, 1] = flip[:, :, 1]
            bgra[:, :, 2] = flip[:, :, 0]
            bgra[:, :, 3] = flip[:, :, 3]
            mask_row = ((sz + 31) // 32) * 4
            and_buf = bytearray(mask_row * sz)
            for y in range(sz):
                for x in range(sz):
                    if bgra[y, x, 3] == 0:
                        and_buf[y * mask_row + (x >> 3)] |= (0x80 >> (x & 7))
            entries.append((sz, bih + bgra.tobytes() + bytes(and_buf)))

    offset = 6 + 16 * len(entries)
    dir_bytes = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
    payload = bytearray()
    for sz, blob in entries:
        w_byte = 0 if sz >= 256 else sz
        dir_bytes.extend(struct.pack("<BBBBHHII", w_byte, w_byte, 0, 0, 1, 32, len(blob), offset))
        payload.extend(blob)
        offset += len(blob)
    out_ico.write_bytes(bytes(dir_bytes) + bytes(payload))
    print(f"Generated {out_1024}, {out_256}, and {out_ico} ({out_ico.stat().st_size} bytes)")

    if compare_path is not None:
        ref_dir = compare_path.parent / "ref_icons"
        wd_path = ref_dir / "whitedesk_github_icon.png"
        ws_path = ref_dir / "whitesee_github_256.png"
        if wd_path.exists() and ws_path.exists():
            wd = Image.open(wd_path).convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
            ws = Image.open(ws_path).convert("RGBA").resize((256, 256), Image.Resampling.LANCZOS)
            sheet = Image.new("RGBA", (1020, 640), (20, 21, 26, 255))
            d = ImageDraw.Draw(sheet)
            d.rectangle([0, 320, 1020, 640], fill=(240, 242, 245, 255))

            for row_idx, y0 in enumerate([22, 342]):
                for col_idx, img in enumerate([wd, ws, icon_256]):
                    x0 = 30 + col_idx * 330
                    sheet.alpha_composite(img, (x0, y0))
                    sheet.alpha_composite(img.resize((48, 48), Image.Resampling.LANCZOS), (x0 + 266, y0 + 70))
                    sheet.alpha_composite(img.resize((32, 32), Image.Resampling.LANCZOS), (x0 + 266, y0 + 135))
            compare_path.parent.mkdir(parents=True, exist_ok=True)
            sheet.save(compare_path, format="PNG")
            print(f"Generated 3-way comparison {compare_path}")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--compare", type=Path, default=None, help="Optional 3-way comparison PNG path")
    args = parser.parse_args()
    res_dir = Path(__file__).resolve().parent.parent / "resources"
    save_outputs(res_dir, args.compare)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
