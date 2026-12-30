#!/usr/bin/env python3
"""Build vfx_ground_fire.dc6 + src/shared/ground_fire_sprites.hpp from D2's
burning-house fire sprites (FX/FY/FZ == groundFireSmall/Medium/Big.dcc).

The three DCC files from d2data.mpq are decoded bit-for-bit (verifying every
bitstream remainder and every frame's coded RLE byte length) and repacked as a
lossless 1-direction DC6 sheet preserving the original cross-act Diablo II
palette indices (0..173) without RGB re-quantization.

Usage:
    python3 tools/build_ground_fire_vfx.py
    python3 tools/build_ground_fire_vfx.py --dcc-dir /path/to/extracted_dccs
"""

from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

import numpy as np

TOOLS_DIR = Path(__file__).resolve().parent
ROOT = TOOLS_DIR.parent
sys.path.insert(0, str(TOOLS_DIR))

import dcc_codec  # noqa: E402
from png_to_dc6 import (  # noqa: E402
    FRAME_HEADER,
    FRAME_TERMINATOR,
    HEADER,
    encode_row,
)

DEFAULT_MPQ = ROOT / "game" / "d2data.mpq"
DEFAULT_OUT_DC6 = (
    ROOT / "assets_d2" / "data" / "global" / "ui" / "magicka" / "vfx_ground_fire.dc6"
)
DEFAULT_OUT_HEADER = ROOT / "src" / "shared" / "ground_fire_sprites.hpp"
DC6_INGAME_PATH = r"data\global\ui\magicka\vfx_ground_fire"

# Objects.txt (160=FX, 161=FY, 162=FZ) and Missiles.txt (groundFire*) are
# byte-identical in d2data.mpq. Each tier has 37 frames:
#   frames 0..9   -> ignition flare-up (Objects.txt Mode 1 OP)
#   frames 10..35 -> 26-frame seamless blazing loop (Objects.txt Start2=10, FrameCnt2=26)
#   frame 36      -> trailing loop frame (kept intact in the 37-frame sequence)
TIERS = (
    ("Small", "groundFireSmall.dcc", r"DATA\GLOBAL\MISSILES\groundFireSmall.dcc"),
    ("Medium", "groundFireMedium.dcc", r"DATA\GLOBAL\MISSILES\groundFireMedium.dcc"),
    ("Big", "groundFireBig.dcc", r"DATA\GLOBAL\MISSILES\groundFireBig.dcc"),
)

W_TBL = (0, 1, 2, 4, 6, 8, 10, 12, 14, 16, 20, 24, 26, 28, 30, 32)
NB_PIX = (0, 1, 1, 2, 1, 2, 2, 3, 1, 2, 2, 3, 2, 3, 3, 4)


def _split_buf_cells(size: int) -> list[int]:
    nb = 1 + (size - 1) // 4
    rem = size - (nb - 1) * 4
    if nb > 1 and rem == 1:
        return [4] * (nb - 2) + [5]
    return [4] * (nb - 1) + [rem]


def _split_frame_cells(off: int, size: int) -> list[int]:
    w0 = 4 - (off % 4)
    if size - w0 <= 1:
        return [size]
    tmp = size - w0 - 1
    nb = 2 + tmp // 4
    if (tmp % 4) == 0:
        nb -= 1
    cells = [w0]
    rem = size - w0
    for _ in range(nb - 2):
        cells.append(4)
        rem -= 4
    cells.append(rem)
    return cells


def decode_blizzard_dcc_dir0(data: bytes) -> tuple[int, int, int, int, list[np.ndarray]]:
    """Decode direction 0 of a Blizzard D2 DCC file with strict verification.

    Returns (width, height, pivot_x, pivot_y, frames) where each frame is a
    (height, width) uint8 array of original Diablo II palette indices.
    """
    if len(data) < 15:
        raise ValueError(f"truncated DCC header: {len(data)} bytes")
    sig, ver, ndirs, fpd, _tag, _final_sz = struct.unpack_from("<BBBiIi", data, 0)
    if sig != 0x74 or ver != 6 or ndirs < 1 or fpd < 1:
        raise ValueError(f"unsupported DCC header: sig={sig:#x} ver={ver} ndirs={ndirs} fpd={fpd}")
    offsets_end = 15 + 4 * ndirs
    if offsets_end > len(data):
        raise ValueError(f"truncated DCC offset table: {ndirs} directions")
    offsets = list(struct.unpack_from(f"<{ndirs}I", data, 15))
    offset = offsets[0]
    end_offset = offsets[1] if ndirs > 1 else len(data)
    if offset >= len(data) or end_offset > len(data):
        raise ValueError(f"DCC offsets out of range: {offset}..{end_offset} (size {len(data)})")
    if end_offset <= offset or (end_offset - offset) * 8 < 32:
        raise ValueError(f"invalid DCC direction span: {offset}..{end_offset}")
    base_bit = offset * 8
    end_bit = end_offset * 8
    reader = dcc_codec._BitReader(data, base_bit + 32, end_bit - base_bit - 32)

    comp_flag = reader.read(2)
    widths = [W_TBL[reader.read(4)] for _ in range(7)]

    raw_frames = []
    for _ in range(fpd):
        _var0 = reader.read(widths[0])
        w = reader.read(widths[1])
        h = reader.read(widths[2])
        xoff = reader.read_signed(widths[3])
        yoff = reader.read_signed(widths[4])
        opt = reader.read(widths[5])
        coded_bytes = reader.read(widths[6])
        bottom_up = reader.read(1)
        raw_frames.append((w, h, xoff, yoff, opt, coded_bytes, bottom_up))

    opt_total = sum(f[4] for f in raw_frames)
    if opt_total > 0:
        if reader.pos % 8 != 0:
            reader.read(8 - (reader.pos % 8))
        reader.pos += opt_total * 8

    ec_size = reader.read(20) if (comp_flag & 2) else 0
    pm_size = reader.read(20)
    et_size = reader.read(20) if (comp_flag & 1) else 0
    rp_size = reader.read(20) if (comp_flag & 1) else 0

    mask = reader.read_ints(256, 1).astype(bool)
    local_pal = np.nonzero(mask)[0].astype(np.uint8)

    pos = reader.pos
    ec_start = pos
    ec = dcc_codec._BitReader(data, pos, ec_size)
    pos += ec_size
    pm_start = pos
    pm = dcc_codec._BitReader(data, pos, pm_size)
    pos += pm_size
    et_start = pos
    et = dcc_codec._BitReader(data, pos, et_size)
    pos += et_size
    rp_start = pos
    rp = dcc_codec._BitReader(data, pos, rp_size)
    pos += rp_size
    pcd = dcc_codec._BitReader(data, pos, end_bit - pos)

    boxes = []
    for w, h, xoff, yoff, _opt, coded_bytes, bu in raw_frames:
        xmin = xoff
        ymin = yoff if bu else (yoff - h + 1)
        boxes.append((xmin, ymin, xmin + w - 1, ymin + h - 1, w, h, coded_bytes))

    dxmin = min(b[0] for b in boxes)
    dymin = min(b[1] for b in boxes)
    dxmax = max(b[2] for b in boxes)
    dymax = max(b[3] for b in boxes)
    canvas_w = dxmax - dxmin + 1
    canvas_h = dymax - dymin + 1

    nb_w = len(_split_buf_cells(canvas_w))
    nb_h = len(_split_buf_cells(canvas_h))
    buf: list[tuple[int, int, int, int, list[int]] | None] = [None] * (nb_w * nb_h)

    frame_entries = []
    for xmin, ymin, _xmax, _ymax, w, h, coded_bytes in boxes:
        rx0 = xmin - dxmin
        ry0 = ymin - dymin
        xcs = _split_frame_cells(rx0, w)
        ycs = _split_frame_cells(ry0, h)
        bx0 = rx0 // 4
        by0 = ry0 // 4
        entries = []
        py = ry0
        for cy, ch in enumerate(ycs):
            px = rx0
            for cx, cw in enumerate(xcs):
                slot = (by0 + cy) * nb_w + (bx0 + cx)
                if not 0 <= slot < len(buf):
                    raise ValueError(f"DCC cell slot out of range: {slot}")
                prev = buf[slot]
                is_eq = False
                if prev is not None:
                    pw, ph, px0, py0, pval = prev
                    if ec_size > 0 and ec.read(1) == 1:
                        is_eq = True
                        entries.append((px, py, cw, ch, None, (px0, py0, pw, ph)))
                        buf[slot] = (cw, ch, px, py, pval)
                    if not is_eq:
                        mask4 = pm.read(4)
                else:
                    pval = [0, 0, 0, 0]
                    mask4 = 0xF

                if not is_eq:
                    nb_pix = NB_PIX[mask4]
                    stack: list[int] = []
                    if nb_pix > 0:
                        enc = et.read(1) if et_size > 0 else 0
                        last_p = 0
                        for _ in range(nb_pix):
                            if enc == 1:
                                val = rp.read(8)
                            else:
                                val = last_p
                                while True:
                                    disp = pcd.read(4)
                                    val += disp
                                    if disp != 15:
                                        break
                            if val == last_p:
                                break
                            last_p = val
                            stack.append(val)
                    rev = list(reversed(stack))
                    new_val = [0, 0, 0, 0]
                    ri = 0
                    for i in range(4):
                        if mask4 & (1 << i):
                            new_val[i] = rev[ri] if ri < len(rev) else 0
                            ri += 1
                        else:
                            new_val[i] = pval[i]
                    buf[slot] = (cw, ch, px, py, new_val)
                    entries.append((px, py, cw, ch, new_val, None))
                px += cw
            py += ch
        frame_entries.append((rx0, ry0, w, h, coded_bytes, entries))

    images: list[np.ndarray] = []
    prev_canvas = np.zeros((canvas_h, canvas_w), dtype=np.uint8)
    for fi, (rx0, ry0, w, h, coded_bytes, entries) in enumerate(frame_entries):
        canvas = np.zeros((canvas_h, canvas_w), dtype=np.uint8)
        for px, py, cw, ch, val, eq_src in entries:
            if eq_src is not None:
                sx, sy, sw, sh = eq_src
                if sw == cw and sh == ch:
                    canvas[py : py + ch, px : px + cw] = prev_canvas[sy : sy + ch, sx : sx + cw]
            else:
                assert val is not None
                if val[0] == val[1]:
                    picks = np.zeros(cw * ch, dtype=np.int32)
                else:
                    mode = 1 if val[1] == val[2] else 2
                    picks = pcd.read_ints(cw * ch, mode)
                lookup = np.asarray(val, dtype=np.int32)[picks]
                if lookup.size and (
                    int(lookup.min()) < 0 or int(lookup.max()) >= len(local_pal)
                ):
                    raise ValueError(
                        f"DCC palette lookup out of range: "
                        f"{int(lookup.min())}..{int(lookup.max())} (palette {len(local_pal)})"
                    )
                canvas[py : py + ch, px : px + cw] = local_pal[lookup].reshape(ch, cw)
        frame_grid = canvas[ry0 : ry0 + h, rx0 : rx0 + w]
        actual_rle = dcc_codec._dc6_rle_len(frame_grid)
        if actual_rle != coded_bytes:
            raise ValueError(
                f"frame {fi} coded_bytes mismatch: decoded={actual_rle} expected={coded_bytes}"
            )
        images.append(canvas)
        prev_canvas = canvas

    if (ec.pos - ec_start) != ec_size:
        raise ValueError(f"ec remainder: {ec_size - (ec.pos - ec_start)}")
    if (pm.pos - pm_start) != pm_size:
        raise ValueError(f"pm remainder: {pm_size - (pm.pos - pm_start)}")
    if (et.pos - et_start) != et_size:
        raise ValueError(f"et remainder: {et_size - (et.pos - et_start)}")
    if (rp.pos - rp_start) != rp_size:
        raise ValueError(f"rp remainder: {rp_size - (rp.pos - rp_start)}")
    pcd_rem = end_bit - pcd.pos
    if not 0 <= pcd_rem <= 7:
        raise ValueError(f"pcd trailing bits out of range: {pcd_rem}")

    return canvas_w, canvas_h, -dxmin, -dymin, images


def read_dcc_bytes(filename: str, mpq_path: str, dcc_dir: Path | None, mpq_file: Path) -> bytes:
    if dcc_dir is not None:
        local = dcc_dir / filename
        if local.is_file():
            return local.read_bytes()
        raise FileNotFoundError(f"missing DCC in --dcc-dir: {local}")

    mpqcli = shutil.which("mpqcli")
    if mpqcli is None:
        raise RuntimeError("mpqcli not found on PATH (or pass --dcc-dir)")
    if not mpq_file.is_file():
        raise FileNotFoundError(f"MPQ archive not found: {mpq_file}")
    proc = subprocess.run([mpqcli, "read", str(mpq_file), mpq_path], capture_output=True)
    if proc.returncode != 0 or not proc.stdout:
        raise RuntimeError(f"mpqcli failed to read {mpq_path} from {mpq_file}")
    return proc.stdout


def pack_indexed_dc6(frames: list[np.ndarray]) -> bytes:
    """Pack raw uint8 palette-index frames into a lossless 1-direction DC6."""
    if not frames:
        raise ValueError("no frames to pack")
    cursor = HEADER.size + 4 * len(frames)
    pointers: list[int] = []
    blobs: list[bytes] = []
    for grid in frames:
        height, width = grid.shape
        stream = b"".join(encode_row(grid[y].tolist()) for y in range(height - 1, -1, -1))
        next_block = cursor + FRAME_HEADER.size + len(stream) + 3
        pointers.append(cursor)
        blobs.append(
            FRAME_HEADER.pack(0, width, height, 0, 0, 0, next_block, len(stream))
            + stream
            + FRAME_TERMINATOR
        )
        cursor = next_block
    header = HEADER.pack(6, 1, 0, 0xEEEEEEEE, 1, len(frames))
    table = b"".join(struct.pack("<I", p) for p in pointers)
    return header + table + b"".join(blobs)


def emit_header(out_path: Path, metrics: list[tuple[str, int, int, int, int, int, int]]) -> None:
    total_frames = sum(m[6] for m in metrics)
    lines = [
        "#pragma once",
        "",
        "// Auto-generated by tools/build_ground_fire_vfx.py — DO NOT EDIT.",
        "// Lossless Diablo II burning-house fire sprites (FX/FY/FZ == groundFireSmall/Medium/Big).",
        "",
        "#include <cstdint>",
        "",
        "namespace magicka::ground_fire_sprites {",
        "",
        f'constexpr char kGroundFirePath[] = "{DC6_INGAME_PATH.replace(chr(92), chr(92) * 2)}";',
        "",
        f"constexpr int kTierCount = {len(metrics)};",
        "constexpr int kTierSmall = 0;",
        "constexpr int kTierMedium = 1;",
        "constexpr int kTierBig = 2;",
        "",
        "// Objects.txt (FX/FY/FZ): Mode 1 OP grow-in (frames 0..9), Mode 2 ON seamless",
        "// 26-frame blazing loop (Start2=10, FrameCnt2=26) at FrameDelta=256 (25 FPS).",
        "constexpr int kFramesPerTier = 37;",
        "constexpr int kGrowFrames = 10;",
        "constexpr int kLoopStart = 10;",
        "constexpr int kLoopCount = 26;",
        "constexpr int kFrameMs = 40;",
        f"constexpr int kTotalFrames = {total_frames};",
        "",
        "struct TierMetrics {",
        "    std::int32_t baseFrame;",
        "    std::int32_t frameCount;",
        "    std::int32_t width;",
        "    std::int32_t height;",
        "    std::int32_t pivotX;",
        "    std::int32_t pivotY;",
        "};",
        "",
        "constexpr TierMetrics kTiers[kTierCount] = {",
    ]
    for name, base, w, h, px, py, count in metrics:
        lines.append(f"    {{{base}, {count}, {w}, {h}, {px}, {py}}},  // {name}")
    lines += [
        "};",
        "",
        "}  // namespace magicka::ground_fire_sprites",
        "",
    ]
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--mpq", type=Path, default=DEFAULT_MPQ, help="path to d2data.mpq")
    parser.add_argument(
        "--dcc-dir",
        type=Path,
        default=None,
        help="optional directory containing pre-extracted groundFire*.dcc files",
    )
    parser.add_argument("--out-dc6", type=Path, default=DEFAULT_OUT_DC6)
    parser.add_argument("--out-header", type=Path, default=DEFAULT_OUT_HEADER)
    args = parser.parse_args(argv)

    all_frames: list[np.ndarray] = []
    metrics: list[tuple[str, int, int, int, int, int, int]] = []
    max_idx = 0

    for tier_name, filename, mpq_path in TIERS:
        raw = read_dcc_bytes(filename, mpq_path, args.dcc_dir, args.mpq)
        w, h, px, py, frames = decode_blizzard_dcc_dir0(raw)
        base = len(all_frames)
        for f in frames:
            max_idx = max(max_idx, int(f.max()))
        all_frames.extend(frames)
        metrics.append((tier_name, base, w, h, px, py, len(frames)))
        print(
            f"  {tier_name:6s} ({filename:20s}): {len(frames)} frames, "
            f"{w}x{h}, pivot=({px},{py}), base={base}"
        )

    if max_idx > 0xDF:
        raise ValueError(f"unexpected act-dependent palette index {max_idx:#x} > 0xDF")

    dc6_bytes = pack_indexed_dc6(all_frames)
    args.out_dc6.parent.mkdir(parents=True, exist_ok=True)
    args.out_dc6.write_bytes(dc6_bytes)
    emit_header(args.out_header, metrics)
    print(
        f"wrote {args.out_dc6} ({len(dc6_bytes)} bytes, {len(all_frames)} frames, max_pal={max_idx})"
    )
    print(f"wrote {args.out_header}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
