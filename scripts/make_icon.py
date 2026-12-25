"""Generate WhiteDesk-matched blue-background WhitePin icons (.png & .ico)."""

from __future__ import annotations

import argparse
import math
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


def sd_mountain(
    px: np.ndarray,
    py: np.ndarray,
    x_peak: float,
    y_top: float,
    slope: float,
    r_tip: float,
) -> np.ndarray:
    """Signed distance to a smooth rounded mountain peak (negative below ridge)."""
    ridge_y = y_top + slope * (np.hypot(px - x_peak, r_tip) - r_tip)
    return (ridge_y - py) / np.sqrt(1.0 + slope * slope)


PIN_TIP_X = 162.0
PIN_TIP_Y = 79.0
PIN_LEN = 59.5
PIN_ANGLE_DEG = 41.0
PIN_SCALE = PIN_LEN / 59.0


def pin_local_coords(
    fx: np.ndarray,
    fy: np.ndarray,
    u: float,
    offset_x: float = 0.0,
    offset_y: float = 0.0,
) -> tuple[np.ndarray, np.ndarray]:
    rad = math.radians(PIN_ANGLE_DEG)
    ux, uy = math.sin(rad), -math.cos(rad)
    vx, vy = math.cos(rad), math.sin(rad)
    dx = (fx - offset_x * u) - PIN_TIP_X * u
    dy = (fy - offset_y * u) - PIN_TIP_Y * u
    return dx * ux + dy * uy, dx * vx + dy * vy


def sd_pushpin(fx: np.ndarray, fy: np.ndarray, u: float, offset_x: float = 0.0, offset_y: float = 0.0) -> np.ndarray:
    """Refined Apple SF-Symbol pin.fill-style geometric pushpin anchored at upper-right."""
    lu, lv = pin_local_coords(fx, fy, u, offset_x, offset_y)
    L = PIN_LEN * u
    s = PIN_SCALE
    d_needle = sd_uneven_capsule(lv, lu, y0=0.9 * u * s, r0=1.55 * u * s, y1=0.39 * L, r1=3.9 * u * s)
    d_collar = sd_round_rect(lv, lu, 0.0, 0.43 * L, 17.5 * u * s, 4.9 * u * s, 3.8 * u * s)
    d_neck = sd_sym_tapered_y(lv, lu, y0=0.45 * L, w0=10.6 * u * s, y1=0.88 * L, w1=7.4 * u * s, r=0.9 * u * s)
    d_crown = sd_round_rect(lv, lu, 0.0, 0.935 * L, 14.0 * u * s, 4.6 * u * s, 3.6 * u * s)

    upper = smin(d_crown, d_neck, 2.9 * u * s)
    upper = smin(upper, d_collar, 2.7 * u * s)
    return np.minimum(upper, d_needle)


def render_icon_rgba(size: int) -> Image.Image:
    """Render WhiteSee-matched 82.8% (212x212 @ 256) white squircle + blue card + blue pushpin."""
    s = float(size)
    u = s / 256.0
    aa = max(0.65, 0.85 * (64.0 / max(size, 64)))

    # Exact WhiteSee footprint: opaque 22..233 (212x212 @ 256), tight 1px shadow 21..234
    pad = 22.0 * u if size >= 32 else 10.0 * u
    box = s - 2.0 * pad
    cx, cy = s * 0.5, s * 0.5
    hx, hy = box * 0.5, box * 0.5
    rad = box * 0.214

    ys = np.arange(size, dtype=np.float32)[:, None] + 0.5
    xs = np.arange(size, dtype=np.float32)[None, :] + 0.5
    gy = clamp01((ys - pad) / max(1.0, box))

    # Crisp clean WhiteSee-matched outer edge + ultra-tight bottom-weighted neutral shadow
    d_tile = sd_round_rect(xs, ys, cx, cy, hx, hy, rad)
    d_tile_sh = sd_round_rect(xs, ys - 1.15 * u, cx, cy, hx, hy, rad)
    sh_outer_alpha = clamp01(1.0 - np.maximum(0.0, d_tile_sh) / max(1.0, 2.2 * u))
    sh_outer_alpha = (sh_outer_alpha * sh_outer_alpha) * (0.11 if size >= 32 else 0.08)
    # Suppress top-edge halo so light backgrounds look super clean like WhiteSee
    sh_outer_alpha = sh_outer_alpha * clamp01(0.18 + gy * 0.82)
    tile_cov = clamp01(0.5 - d_tile / aa)

    # Pure crisp white tile surface (#FDFDFD -> #FAFAFA) with whisper-soft bottom hairline
    tr = 0.992 - gy * 0.011
    tg = 0.992 - gy * 0.011
    tb = 0.993 - gy * 0.010

    rim_w = max(0.75, 1.05 * u)
    rim = clamp01(1.0 - np.abs(d_tile + rim_w * 0.6) / max(0.75, rim_w)) * (0.018 + gy * 0.042)
    tr = tr * (1.0 - rim) + 0.66 * rim
    tg = tg * (1.0 - rim) + 0.70 * rim
    tb = tb * (1.0 - rim) + 0.78 * rim

    # Centered, enlarged WhiteSee-matched blue landscape photo card (~70% of white tile width)
    card_cx, card_cy = 128.0 * u, 128.0 * u
    card_hx, card_hy, card_r = 74.5 * u, 61.5 * u, 19.0 * u

    # Soft blue-tinted drop shadow cast by card onto white tile
    d_card_shad = sd_round_rect(xs, ys - 4.0 * u, card_cx, card_cy, card_hx, card_hy, card_r)
    sh_card = clamp01(1.0 - np.maximum(0.0, d_card_shad) / max(1.0, 11.0 * u))
    sh_card = (sh_card * sh_card) * 0.16
    tr = tr * (1.0 - sh_card) + 0.04 * sh_card
    tg = tg * (1.0 - sh_card) + 0.18 * sh_card
    tb = tb * (1.0 - sh_card) + 0.48 * sh_card

    d_card = sd_round_rect(xs, ys, card_cx, card_cy, card_hx, card_hy, card_r)
    card_cov = clamp01(0.5 - d_card / aa)
    cgx = clamp01((xs - (card_cx - card_hx)) / max(1.0, 2.0 * card_hx))
    cgy = clamp01((ys - (card_cy - card_hy)) / max(1.0, 2.0 * card_hy))

    # WhiteSee-matched rich diagonal royal-azure -> bright sky-cyan gradient
    ct_r = 0.012 + cgx * 0.25 - cgy * 0.04
    ct_g = 0.36 + cgx * 0.48 - cgy * 0.14
    ct_b = 0.92 + cgx * 0.08 - cgy * 0.07
    sun_glow = np.maximum(0.0, 1.0 - np.hypot((cgx - 0.78) * 1.25, (cgy - 0.26) * 1.4)) * 0.16
    cr = clamp01(ct_r + sun_glow * 0.7)
    cg = clamp01(ct_g + sun_glow * 0.95)
    cb = clamp01(ct_b + sun_glow * 0.4)

    if size >= 24:
        d_inner = sd_round_rect(xs, ys, card_cx, card_cy, card_hx, card_hy, card_r)
        # Luminous upper-right sun matching WhiteSee's exact landscape composition
        sun_cx, sun_cy, sun_rad = 166.0 * u, 100.0 * u, 15.2 * u
        d_sun_sh = np.hypot(xs - sun_cx, ys - (sun_cy + 2.2 * u)) - sun_rad
        sun_sh = clamp01(1.0 - np.maximum(0.0, d_sun_sh) / max(1.0, 7.0 * u))
        sun_sh = (sun_sh * sun_sh) * 0.14 * clamp01(0.5 - d_inner / aa)
        cr = cr * (1.0 - sun_sh) + 0.02 * sun_sh
        cg = cg * (1.0 - sun_sh) + 0.30 * sun_sh
        cb = cb * (1.0 - sun_sh) + 0.68 * sun_sh

        d_sun = np.hypot(xs - sun_cx, ys - sun_cy) - sun_rad
        sun_cov = clamp01(0.5 - np.maximum(d_sun, d_inner) / aa)
        s_gy = clamp01((ys - (sun_cy - sun_rad)) / max(1.0, 2.0 * sun_rad))
        cr = cr * (1.0 - sun_cov) + (0.95 - s_gy * 0.16) * sun_cov
        cg = cg * (1.0 - sun_cov) + (0.99 - s_gy * 0.05) * sun_cov
        cb = cb * (1.0 - sun_cov) + (1.00 - s_gy * 0.01) * sun_cov

        # Right smaller mountain peak (matching WhiteSee proportions)
        d_mtn2 = np.maximum(sd_mountain(xs, ys, 163.5 * u, 134.5 * u, 0.90, 7.5 * u), d_inner)
        m2_cov = clamp01(0.5 - d_mtn2 / aa)
        m2_t = clamp01((ys - 134.5 * u) / max(1.0, 56.0 * u))
        m2_r = 0.04 - m2_t * 0.03
        m2_g = 0.65 - m2_t * 0.23
        m2_b = 0.98 - m2_t * 0.05
        cr = cr * (1.0 - m2_cov) + m2_r * m2_cov
        cg = cg * (1.0 - m2_cov) + m2_g * m2_cov
        cb = cb * (1.0 - m2_cov) + m2_b * m2_cov

        # Subtle seam shadow cast by left peak onto right peak
        d_mtn1_sh = np.maximum(sd_mountain(xs - 3.2 * u, ys - 1.8 * u, 108.5 * u, 113.5 * u, 0.92, 8.5 * u), d_inner)
        m1_sh = clamp01(1.0 - np.maximum(0.0, d_mtn1_sh) / max(1.0, 5.0 * u)) * m2_cov * 0.28
        cr = cr * (1.0 - m1_sh)
        cg = cg * (1.0 - m1_sh)
        cb = cb * (1.0 - m1_sh)

        # Left taller peak (#0A8CFF peak -> #0034B8 deep base)
        d_mtn1 = np.maximum(sd_mountain(xs, ys, 108.5 * u, 113.5 * u, 0.92, 8.5 * u), d_inner)
        m1_cov = clamp01(0.5 - d_mtn1 / aa)
        m1_t = clamp01((ys - 113.5 * u) / max(1.0, 76.0 * u))
        m1_r = 0.035 - m1_t * 0.032
        m1_g = 0.56 - m1_t * 0.36
        m1_b = 0.98 - m1_t * 0.25
        cr = cr * (1.0 - m1_cov) + m1_r * m1_cov
        cg = cg * (1.0 - m1_cov) + m1_g * m1_cov
        cb = cb * (1.0 - m1_cov) + m1_b * m1_cov

        card_rim = clamp01(1.0 - np.abs(d_card + 1.2 * u) / max(0.8, 1.4 * u)) * (1.0 - cgy * 0.8) * 0.20
        cr = clamp01(cr + card_rim)
        cg = clamp01(cg + card_rim)
        cb = clamp01(cb + card_rim)

    r = tr * (1.0 - card_cov) + cr * card_cov
    g = tg * (1.0 - card_cov) + cg * card_cov
    b = tb * (1.0 - card_cov) + cb * card_cov

    lu, lv = pin_local_coords(xs, ys, u)
    d_pin = sd_pushpin(xs, ys, u)
    s_pin = PIN_SCALE

    # Crisp dark-blue pinhole puncture right where needle enters the card's upper-right edge
    if size >= 32:
        hx_n = (xs - (PIN_TIP_X - 0.3) * u) / (3.6 * u * s_pin)
        hy_n = (ys - (PIN_TIP_Y + 1.0) * u) / (2.2 * u * s_pin)
        d_hole = (np.hypot(hx_n, hy_n) - 1.0) * 2.2 * u * s_pin
        hole = clamp01(0.5 - d_hole / max(1.0, 1.4 * u)) * 0.44 * card_cov
        r = r * (1.0 - hole) + 0.012 * hole
        g = g * (1.0 - hole) + 0.08 * hole
        b = b * (1.0 - hole) + 0.28 * hole

    # Clean white separation halo around upper-right coral pin over the blue card
    tip_t = clamp01((lu - 1.5 * u) / (12.0 * u * s_pin))
    base_halo = (3.8 * u if size >= 32 else 2.6 * u)
    halo_w = base_halo * (0.55 + 0.45 * tip_t)
    halo_cov = clamp01(0.5 - (d_pin - halo_w) / aa) * card_cov * clamp01((lu + 1.0 * u) / (3.0 * u))
    r = r * (1.0 - halo_cov) + 0.994 * halo_cov
    g = g * (1.0 - halo_cov) + 0.996 * halo_cov
    b = b * (1.0 - halo_cov) + 1.000 * halo_cov

    # Soft grounded warm-tinted drop shadow under coral pushpin
    d_pin_shad = sd_pushpin(xs, ys, u, offset_x=0.8, offset_y=3.0)
    sh_pin = clamp01(1.0 - np.maximum(0.0, d_pin_shad) / max(1.0, 6.8 * u * s_pin))
    sh_pin = (sh_pin * sh_pin) * (0.20 + 0.07 * tip_t)
    r = r * (1.0 - sh_pin) + 0.30 * sh_pin
    g = g * (1.0 - sh_pin) + 0.04 * sh_pin
    b = b * (1.0 - sh_pin) + 0.05 * sh_pin

    # Refined Apple coral-red dimensional pushpin (#DC2922 -> #FF6854)
    pt = clamp01(lu / (PIN_LEN * u))
    side = clamp01(0.5 - lv / (18.0 * u * s_pin))
    pr = 0.85 + pt * 0.14 + side * 0.05
    pg = 0.15 + pt * 0.23 + side * 0.12
    pb = 0.13 + pt * 0.15 + side * 0.09

    spec = np.exp(-((lv + 5.0 * u * s_pin) / (5.0 * u * s_pin)) ** 2) * clamp01(pt * 1.3) * 0.14
    rim_inner = clamp01(1.0 - np.abs(d_pin + 1.3 * u) / max(0.8, 1.8 * u)) * side * 0.14
    shade_bot = clamp01((lv - 2.8 * u * s_pin) / (14.0 * u * s_pin)) * 0.16
    pr = clamp01(pr + spec + rim_inner - shade_bot * 0.5)
    pg = clamp01(pg + spec * 1.0 + rim_inner - shade_bot * 0.65)
    pb = clamp01(pb + spec * 0.7 + rim_inner * 0.65 - shade_bot * 0.35)

    pin_cov = clamp01(0.5 - d_pin / aa)
    r = r * (1.0 - pin_cov) + pr * pin_cov
    g = g * (1.0 - pin_cov) + pg * pin_cov
    b = b * (1.0 - pin_cov) + pb * pin_cov

    out_a = clamp01(tile_cov + sh_outer_alpha * (1.0 - tile_cov))
    sh_r, sh_g, sh_b = 0.08, 0.12, 0.22
    pm_r = r * tile_cov + sh_r * sh_outer_alpha * (1.0 - tile_cov)
    pm_g = g * tile_cov + sh_g * sh_outer_alpha * (1.0 - tile_cov)
    pm_b = b * tile_cov + sh_b * sh_outer_alpha * (1.0 - tile_cov)
    safe_a = np.maximum(out_a, 1e-5)
    out_r = np.where(out_a > 1e-5, pm_r / safe_a, 0.0)
    out_g = np.where(out_a > 1e-5, pm_g / safe_a, 0.0)
    out_b = np.where(out_a > 1e-5, pm_b / safe_a, 0.0)

    rgba = np.empty((size, size, 4), dtype=np.uint8)
    rgba[:, :, 0] = (clamp01(out_r) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 1] = (clamp01(out_g) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 2] = (clamp01(out_b) * 255.0 + 0.5).astype(np.uint8)
    rgba[:, :, 3] = (out_a * 255.0 + 0.5).astype(np.uint8)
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
