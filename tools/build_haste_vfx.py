#!/usr/bin/env python3
"""Build assets_d2/data/global/ui/magicka/vfx_haste.dc6 and src/shared/haste_sprites.hpp.

Decodes the actual player wizard RN DCC sprite (16 directions x 8 frames) into
3 dimmed pure-neutral additive luminance tiers (384 frames) plus 4 soft radial
golden-white cast-flash bloom frames (total 388 frames).

Using dimmed neutral pixel values (RGB 16..108) with D2 DrawCellContext draw_mode=3
(additive: dst = min(255, bg + src)) reproduces Magicka 1's translucent glowing white
afterimage silhouettes without clipping to solid opaque #FFFFFF or murky alpha gray.
Silhouettes are scaled slightly down (90%) around the feet pivot so ghosts sit cleanly
inside the live wizard's proportions.
Strictly uses verified cross-act palette indices (1..224 + 0xFF, zero 225..254).
"""

from __future__ import annotations

import struct
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import dcc_codec  # noqa: E402
import vfx_dc6_lib  # noqa: E402

TR_DIR = ROOT / "assets_d2/data/global/CHARS/SO/TR"
PAL_ACT1 = ROOT / "assets_d2/palettes/act1_pal.dat"
PAL_UNITS = ROOT / "assets_d2/palettes/units_pal.dat"
OUT_DC6 = ROOT / "assets_d2/data/global/ui/magicka/vfx_haste.dc6"
OUT_HPP = ROOT / "src/shared/haste_sprites.hpp"

SOURCE_DCC = "SOTRLITRNHTH.DCC"

# Fixed canvas centered around the wizard's feet pivot (0, 0).
CANVAS_W = 68
CANVAS_H = 92
PIVOT_X = 34
PIVOT_Y = 76
SILHOUETTE_SCALE = 0.90

# Cast flash bloom sprite dimensions (compact glow hugging wizard torso).
FLASH_W = 84
FLASH_H = 84
FLASH_FRAMES = 4

# 3 dimmed additive brightness tiers (front -> mid -> tail):
# (min_lum, max_lum, core_cov, edge_cov)
TIERS = [
    (48.0, 108.0, 0.55, 0.28),  # Tier 0: newest translucent glowing white ghost
    (28.0, 66.0, 0.55, 0.30),   # Tier 1: mid fading translucent glow
    (16.0, 36.0, 0.55, 0.34),   # Tier 2: soft tail whisper
]

BAYER4 = (
    np.array(
        [
            [0, 8, 2, 10],
            [12, 4, 14, 6],
            [3, 11, 1, 9],
            [15, 7, 13, 5],
        ],
        dtype=np.float32,
    )
    + 0.5
) / 16.0


def load_shared_palettes():
    act1 = np.fromfile(PAL_ACT1, dtype=np.uint8).reshape(256, 3)[:, ::-1]
    units = np.fromfile(PAL_UNITS, dtype=np.uint8).reshape(256, 3)[:, ::-1]
    neutral_indices = []
    neutral_lums = []
    for i in range(1, 256):
        if 225 <= i <= 254:
            continue
        r1, g1, b1 = [int(x) for x in act1[i]]
        r2, g2, b2 = [int(x) for x in units[i]]
        # Strictly pure grayscale (R == G == B) prevents brownish cast on dark floors.
        if (r1, g1, b1) == (r2, g2, b2) and r1 == g1 == b1:
            lum = float(r1)
            if lum >= 16.0:
                neutral_indices.append(i)
                neutral_lums.append(lum)
    order = np.argsort(neutral_lums)
    neutral_indices = np.array([neutral_indices[k] for k in order], dtype=np.uint8)
    neutral_lums = np.array([neutral_lums[k] for k in order], dtype=np.float32)

    # Also build safe shared RGB table (1..224 + 255) for warm golden-white flash bloom.
    safe_idx = [i for i in range(1, 225) if tuple(act1[i]) == tuple(units[i])]
    safe_idx.append(255)
    safe_idx_arr = np.array(safe_idx, dtype=np.uint8)
    safe_rgb_arr = act1[safe_idx_arr].astype(np.float32)
    return act1, neutral_indices, neutral_lums, safe_idx_arr, safe_rgb_arr


def map_lum_to_neutral(
    lum_grid: np.ndarray, mask: np.ndarray, neutral_idx: np.ndarray, neutral_lums: np.ndarray
) -> np.ndarray:
    out = np.zeros(lum_grid.shape, dtype=np.uint8)
    if not np.any(mask):
        return out
    vals = lum_grid[mask]
    pos = np.searchsorted(neutral_lums, vals)
    pos = np.clip(pos, 0, len(neutral_lums) - 1)
    prev = np.maximum(pos - 1, 0)
    choose_prev = np.abs(vals - neutral_lums[prev]) < np.abs(vals - neutral_lums[pos])
    best = np.where(choose_prev, prev, pos)
    out[mask] = neutral_idx[best]
    return out


def decode_dcc_all_frames(dcc_path: Path):
    data = dcc_path.read_bytes()
    magic, version, ndirs, fpd, _unk, _total = struct.unpack_from(
        dcc_codec.HEADER_STRUCT, data, 0
    )
    if magic != dcc_codec.MAGIC or version != dcc_codec.VERSION:
        raise RuntimeError(f"Unexpected DCC header in {dcc_path}")

    offsets = list(
        struct.unpack_from(f"<{ndirs}I", data, dcc_codec.HEADER_FIXED_SIZE)
    ) + [len(data)]

    out = []
    for d in range(ndirs):
        start, end = offsets[d], offsets[d + 1]
        r = dcc_codec._BitReader(data, start * 8 + 32, (end - start) * 8 - 32)
        if r.read(2) != 1:
            raise RuntimeError(f"Compressed DCC direction in {dcc_path}")
        widths = [dcc_codec.W_TBL[r.read(4)] for _ in range(7)]
        hdrs = []
        for _ in range(fpd):
            r.read(widths[0])
            w = r.read(widths[1])
            h = r.read(widths[2])
            xo = r.read_signed(widths[3])
            yo = r.read_signed(widths[4])
            r.read(widths[5])
            r.read(widths[6])
            r.read(1)
            hdrs.append((w, h, xo, yo))
        dxmin = min(h[2] for h in hdrs)
        dymin = min(h[3] - h[1] for h in hdrs)
        _opaque, imgs, _outsize = dcc_codec._decode_direction(data, start, end, fpd)
        out.append((imgs, dxmin, dymin))
    return ndirs, fpd, out


def make_tier_silhouette(
    idx_grid: np.ndarray,
    dxmin: int,
    dymin: int,
    pal_rgb: np.ndarray,
    neutral_idx: np.ndarray,
    neutral_lums: np.ndarray,
    tier_cfg: tuple[float, float, float, float],
) -> np.ndarray:
    min_lum, max_lum, core_thr, edge_thr = tier_cfg
    h, w = idx_grid.shape
    mask_full = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float32)
    lum_full = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float32)

    dst_x0 = PIVOT_X + dxmin
    dst_y0 = PIVOT_Y + dymin
    sx0 = max(0, -dst_x0)
    sy0 = max(0, -dst_y0)
    dx0 = max(0, dst_x0)
    dy0 = max(0, dst_y0)
    cw = min(w - sx0, CANVAS_W - dx0)
    ch = min(h - sy0, CANVAS_H - dy0)
    if cw <= 0 or ch <= 0:
        return np.zeros((CANVAS_H, CANVAS_W), dtype=np.uint8)

    sub = idx_grid[sy0 : sy0 + ch, sx0 : sx0 + cw]
    opaque = sub > 0
    rgb = pal_rgb[sub].astype(np.float32)
    lum = (0.299 * rgb[..., 0] + 0.587 * rgb[..., 1] + 0.114 * rgb[..., 2]) / 255.0

    mask_full[dy0 : dy0 + ch, dx0 : dx0 + cw] = np.where(opaque, 1.0, 0.0)
    lum_full[dy0 : dy0 + ch, dx0 : dx0 + cw] = np.where(opaque, lum, 0.0)

    # Scale slightly down around the feet pivot so ghosts stay slightly smaller
    # than the live wizard model with clean bilinear anti-aliased edges (no bloat).
    ax = float(PIVOT_X)
    ay = float(PIVOT_Y)
    yy, xx = np.mgrid[0:CANVAS_H, 0:CANVAS_W].astype(np.float32)
    src_x = (xx - ax) / SILHOUETTE_SCALE + ax
    src_y = (yy - ay) / SILHOUETTE_SCALE + ay

    x0 = np.floor(src_x).astype(np.int32)
    y0 = np.floor(src_y).astype(np.int32)
    fx = src_x - x0
    fy = src_y - y0

    def sample_mask(sx: np.ndarray, sy: np.ndarray) -> np.ndarray:
        valid = (sx >= 0) & (sx < CANVAS_W) & (sy >= 0) & (sy < CANVAS_H)
        return np.where(
            valid,
            mask_full[np.clip(sy, 0, CANVAS_H - 1), np.clip(sx, 0, CANVAS_W - 1)],
            0.0,
        )

    cov = (
        sample_mask(x0, y0) * (1.0 - fx) * (1.0 - fy)
        + sample_mask(x0 + 1, y0) * fx * (1.0 - fy)
        + sample_mask(x0, y0 + 1) * (1.0 - fx) * fy
        + sample_mask(x0 + 1, y0 + 1) * fx * fy
    )

    ix = np.rint(src_x).astype(np.int32)
    iy = np.rint(src_y).astype(np.int32)
    valid_lum = (ix >= 0) & (ix < CANVAS_W) & (iy >= 0) & (iy < CANVAS_H)
    lum_scaled = np.where(
        valid_lum,
        lum_full[np.clip(iy, 0, CANVAS_H - 1), np.clip(ix, 0, CANVAS_W - 1)],
        0.0,
    )

    core = cov >= core_thr
    # Preserve wizard hood/cloak fold contrast inside the dimmed additive range.
    norm_fold = np.clip(0.28 + 0.85 * (lum_scaled ** 0.78), 0.0, 1.0)
    target_lum = np.zeros((CANVAS_H, CANVAS_W), dtype=np.float32)
    target_lum[core] = min_lum + (max_lum - min_lum) * norm_fold[core]

    # Soft feathered anti-aliased edge within the scaled footprint.
    edge = (~core) & (cov >= edge_thr)
    edge_t = np.clip((cov - edge_thr) / (core_thr - edge_thr), 0.0, 1.0)
    target_lum[edge] = np.maximum(16.0, min_lum * 0.55 * edge_t[edge])

    active = core | edge
    return map_lum_to_neutral(target_lum, active, neutral_idx, neutral_lums)


def make_cast_flash_frames(safe_idx: np.ndarray, safe_rgb: np.ndarray) -> list[np.ndarray]:
    """Generate 4 compact, subtle golden-white additive bloom frames (no hard disc edge)."""
    yy, xx = np.mgrid[0:FLASH_H, 0:FLASH_W].astype(np.float32)
    cx = (FLASH_W - 1) * 0.5
    cy = (FLASH_H - 1) * 0.5
    dx = (xx - cx) / (FLASH_W * 0.5)
    dy = (yy - cy) / (FLASH_H * 0.5)
    # Gently vertical-elliptical profile hugs the wizard's silhouette.
    dist = np.sqrt((dx * 1.12) ** 2 + (dy * 0.92) ** 2)
    bayer = np.tile(BAYER4, (FLASH_H // 4 + 1, FLASH_W // 4 + 1))[:FLASH_H, :FLASH_W]

    # Fixed warm sparkle mote seeds drifting outward across the 4 frames.
    motes = [
        (0.16, -0.28), (-0.24, -0.20), (0.28, 0.12),
        (-0.20, 0.26), (0.04, -0.36), (-0.30, -0.04),
    ]

    frames: list[np.ndarray] = []
    # Intensity & radius envelope across 4 frames (build -> peak -> soft fade -> dissipate).
    specs = [
        (0.58, 0.72),  # frame 0: gentle warm build
        (0.84, 0.95),  # frame 1: soft golden-white peak
        (0.94, 0.60),  # frame 2: expanding soft bloom
        (1.00, 0.32),  # frame 3: fading warm mist
    ]
    for fi, (rad, gain) in enumerate(specs):
        r = dist / rad
        core = np.exp(-3.6 * r * r) * gain
        halo = np.exp(-2.5 * r * r) * 0.42 * gain
        # Smooth radial fade to zero well before sprite border.
        edge_fade = np.clip((0.94 - dist) / 0.34, 0.0, 1.0) ** 1.4
        core *= edge_fade
        halo *= edge_fade
        # Subdued warm golden-white glow so the wizard model remains clearly readable.
        rr = np.clip((core * 1.05 + halo * 1.12) * 135.0, 0.0, 152.0)
        gg = np.clip((core * 0.96 + halo * 0.86) * 127.0, 0.0, 142.0)
        bb = np.clip((core * 0.82 + halo * 0.40) * 113.0, 0.0, 124.0)

        # Add delicate warm sparkle motes drifting outward.
        spread = 0.62 + 0.30 * fi
        for mx, my in motes:
            md2 = (dx - mx * spread) ** 2 + (dy - my * spread) ** 2
            mote = np.exp(-md2 / (0.046 * 0.046)) * gain * 0.82 * edge_fade
            rr = np.clip(rr + mote * 105.0, 0.0, 175.0)
            gg = np.clip(gg + mote * 97.0, 0.0, 165.0)
            bb = np.clip(bb + mote * 65.0, 0.0, 145.0)

        intensity = np.maximum(rr, np.maximum(gg, bb))
        # Ordered dithering in the dim outer feather tail eliminates any visible circular rim.
        active = (intensity >= (4.0 + bayer * 20.0)) & (dist < 0.96)
        out = np.zeros((FLASH_H, FLASH_W), dtype=np.uint8)
        if np.any(active):
            pts = np.stack([rr[active], gg[active], bb[active]], axis=-1)
            # Nearest color in safe shared palette.
            diff = pts[:, None, :] - safe_rgb[None, :, :]
            d2 = np.sum(diff * diff, axis=-1)
            out[active] = safe_idx[np.argmin(d2, axis=-1)]
        frames.append(out)
    return frames


def encode_dc6_from_indices(grids: list[np.ndarray]) -> bytes:
    if not grids:
        raise ValueError("no frames to pack")
    cursor = vfx_dc6_lib.HEADER.size + 4 * len(grids)
    pointers: list[int] = []
    blobs: list[bytes] = []
    for indices in grids:
        height, width = indices.shape
        stream = b"".join(
            vfx_dc6_lib.encode_row(indices[y].tolist())
            for y in range(height - 1, -1, -1)
        )
        next_block = cursor + vfx_dc6_lib.FRAME_HEADER.size + len(stream) + 3
        pointers.append(cursor)
        blobs.append(
            vfx_dc6_lib.FRAME_HEADER.pack(
                0, width, height, 0, 0, 0, next_block, len(stream)
            )
            + stream
            + vfx_dc6_lib.FRAME_TERMINATOR
        )
        cursor = next_block
    header = vfx_dc6_lib.HEADER.pack(6, 1, 0, 0xEEEEEEEE, 1, len(grids))
    table = b"".join(struct.pack("<I", p) for p in pointers)
    return header + table + b"".join(blobs)


def write_hpp(ndirs: int, fpd: int, tier_stride: int, flash_base: int, total: int):
    content = f"""#pragma once

// Auto-generated by tools/build_haste_vfx.py — do not edit by hand.

#include <cstdint>

namespace magicka::client::vfx::haste_sprites {{

constexpr const char* kHastePath = "data\\\\global\\\\ui\\\\magicka\\\\vfx_haste";
constexpr std::int32_t kCanvasW = {CANVAS_W};
constexpr std::int32_t kCanvasH = {CANVAS_H};
constexpr std::int32_t kPivotX = {PIVOT_X};
constexpr std::int32_t kPivotY = {PIVOT_Y};
constexpr std::int32_t kDirs = {ndirs};
constexpr std::int32_t kFramesPerDir = {fpd};
constexpr std::int32_t kTierCount = {len(TIERS)};
constexpr std::int32_t kTierStride = {tier_stride};
constexpr std::int32_t kFlashBase = {flash_base};
constexpr std::int32_t kFlashCount = {FLASH_FRAMES};
constexpr std::int32_t kFlashW = {FLASH_W};
constexpr std::int32_t kFlashH = {FLASH_H};
constexpr std::int32_t kFrameCount = {total};

}}  // namespace magicka::client::vfx::haste_sprites
"""
    OUT_HPP.write_text(content, encoding="utf-8")


def main():
    pal_rgb, neutral_idx, neutral_lums, safe_idx, safe_rgb = load_shared_palettes()
    ndirs, fpd, dirs_data = decode_dcc_all_frames(TR_DIR / SOURCE_DCC)

    all_grids: list[np.ndarray] = []
    for tier_cfg in TIERS:
        for d in range(ndirs):
            imgs, dxmin, dymin = dirs_data[d]
            for f in range(fpd):
                all_grids.append(
                    make_tier_silhouette(
                        imgs[f], dxmin, dymin, pal_rgb, neutral_idx, neutral_lums, tier_cfg
                    )
                )

    flash_base = len(all_grids)
    all_grids.extend(make_cast_flash_frames(safe_idx, safe_rgb))

    # Strict cross-act palette safety check (zero 225..254 indices).
    for fi, g in enumerate(all_grids):
        bad = (g >= 225) & (g <= 254)
        if np.any(bad):
            raise RuntimeError(f"Frame {fi} emitted act-specific palette index!")

    OUT_DC6.parent.mkdir(parents=True, exist_ok=True)
    OUT_DC6.write_bytes(encode_dc6_from_indices(all_grids))
    write_hpp(ndirs, fpd, ndirs * fpd, flash_base, len(all_grids))
    print(
        f"wrote {OUT_DC6} ({OUT_DC6.stat().st_size} bytes, {len(all_grids)} frames: "
        f"{len(TIERS)} tiers x {ndirs}x{fpd} + {FLASH_FRAMES} flash)"
    )
    print(f"wrote {OUT_HPP}")


if __name__ == "__main__":
    main()
