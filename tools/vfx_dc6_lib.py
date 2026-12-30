#!/usr/bin/env python3
"""Fast VFX asset pipeline: palette quantization, DC6 packing, XNB textures.

Builds on tools/png_to_dc6.py (row RLE + frame layout), tools/xnb_tex_extract.py
(XNB/LZX/DXT decoding) and tools/dc6_verify.py (DC6 decoding for previews).
"""

from __future__ import annotations

import math
import re
import struct
from pathlib import Path

import numpy as np
from PIL import Image

import dc6_verify
import png_to_dc6
import xnb_tex_extract as xnb

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PALETTE = ROOT / "assets_d2" / "palettes" / "units_pal.dat"
HEADER = png_to_dc6.HEADER
FRAME_HEADER = png_to_dc6.FRAME_HEADER
FRAME_TERMINATOR = png_to_dc6.FRAME_TERMINATOR
encode_row = png_to_dc6.encode_row


class FastPalette:
    """Diablo II BGR palette with vectorized nearest-colour quantization."""

    def __init__(self, path: Path = DEFAULT_PALETTE) -> None:
        self.path = Path(path)
        raw = np.frombuffer(self.path.read_bytes(), dtype=np.uint8)
        if raw.size != 768:
            raise ValueError(f"{self.path}: expected 768 bytes, got {raw.size}")
        # Stored BGR; index 0 is transparent and 225..254 are act-specific
        # (in Act 1 index 225 is hot magenta 252,0,128 while units_pal.dat stores 0,0,0).
        self.colors = raw.reshape(256, 3)[:, ::-1].copy()
        self._lut = self.colors[1:225].astype(np.int32)

    def nearest(self, rgb: np.ndarray) -> np.ndarray:
        """Nearest shared cross-act palette index (1..224) for an (N,3) uint8/int array."""
        flat = np.asarray(rgb, dtype=np.int32).reshape(-1, 3)
        unique, inverse = np.unique(flat, axis=0, return_inverse=True)
        diff = unique[:, None, :] - self._lut[None, :, :]
        nearest = (diff * diff).sum(axis=2).argmin(axis=1) + 1
        return nearest[inverse.ravel()].astype(np.uint8)

    def quantize_frame(
        self,
        img: Image.Image,
        draw_mode: int,
        additive_cutoff: int = 18,
        alpha_cutoff: int = 96,
    ) -> np.ndarray:
        rgba = np.asarray(img.convert("RGBA"), dtype=np.uint8)
        rgb = rgba[..., :3].astype(np.int32)
        alpha = rgba[..., 3]
        if draw_mode == 3:  # additive: premultiply, drop near-black
            rgb = (rgb * alpha[..., None] + 127) // 255
            visible = rgb.max(axis=2) >= additive_cutoff
        else:  # 1/2/5: alpha cutout
            visible = alpha >= alpha_cutoff
        indices = np.zeros(alpha.shape, dtype=np.uint8)
        if visible.any():
            indices[visible] = self.nearest(rgb[visible])
        return indices


def build_dc6_frames(
    frames: list[tuple[Image.Image, int]], palette: FastPalette
) -> bytes:
    """Encode (image, draw_mode) pairs as a single-direction DC6."""
    if not frames:
        raise ValueError("no frames to pack")
    cursor = HEADER.size + 4 * len(frames)
    pointers: list[int] = []
    blobs: list[bytes] = []
    for image, draw_mode in frames:
        indices = palette.quantize_frame(image, draw_mode)
        height, width = indices.shape
        stream = b"".join(
            encode_row(indices[y].tolist()) for y in range(height - 1, -1, -1)
        )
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


def decode_xnb_texture3d(data: bytes) -> list[Image.Image]:
    """Decode mip 0 of a Texture3D XNB into a list of z-slice RGBA images."""
    if len(data) < 10 or data[:3] != b"XNB":
        raise xnb.XNBError("not an XNB file")
    version, flags = data[4], data[5]
    if version not in (4, 5):
        raise xnb.XNBError(f"unsupported XNB version {version}")
    size = struct.unpack_from("<I", data, 6)[0]
    if size < 10 or size > len(data):
        raise xnb.XNBError("invalid XNB file size")
    payload = data[10:size]
    if flags & 0x80:
        payload = xnb.decompress_xnb_lzx(payload)
    reader = xnb.Reader(payload)
    count = reader.varint()
    if count > 4096:
        raise xnb.XNBError("unreasonable XNB type-reader count")
    readers = [(reader.string(), reader.i32()) for _ in range(count)]
    if reader.varint():
        raise xnb.XNBError("Texture3D has shared resources; unsupported")
    root = reader.varint()
    if root == 0 or root > len(readers):
        raise xnb.XNBError("invalid root type-reader index")
    if "Texture3DReader" not in readers[root - 1][0]:
        raise xnb.XNBError(f"root object is not Texture3D ({readers[root - 1][0]})")
    fmt, width, height, depth, mip_count = (reader.i32() for _ in range(5))
    if min(width, height, depth, mip_count) <= 0:
        raise xnb.XNBError("invalid Texture3D dimensions or mip count")
    mip0 = None
    for mip in range(mip_count):
        chunk = reader.take(reader.i32())
        if mip == 0:
            mip0 = chunk
    assert mip0 is not None
    if version == 4:
        fmt = {1: 0, 28: 4, 30: 5, 32: 6}.get(fmt, fmt)
    if fmt == 0:
        slice_size = width * height * 4
        decode = lambda part: xnb._decode_color(part, width, height, version == 5)
    elif fmt in (4, 5, 6):
        slice_size = ((width + 3) // 4) * ((height + 3) // 4) * (8 if fmt == 4 else 16)
        decode = lambda part: xnb._decode_dxt(part, width, height, fmt)
    else:
        raise xnb.XNBError(f"unsupported Texture3D surface format {fmt}")
    if len(mip0) != slice_size * depth:
        raise xnb.XNBError(
            f"Texture3D mip has {len(mip0)} bytes; expected {slice_size * depth}"
        )
    return [
        decode(mip0[z * slice_size : (z + 1) * slice_size]) for z in range(depth)
    ]


class TextureLoader:
    """Loads Magicka XNB textures, preferring extracted PNG caches."""

    def __init__(self, xnb_dir: Path, cache_dir: Path | None = None) -> None:
        self.xnb_dir = Path(xnb_dir)
        self.cache_dir = Path(cache_dir) if cache_dir else None

    def tex2d(self, stem: str) -> Image.Image:
        if self.cache_dir:
            cached = self.cache_dir / f"{stem}.png"
            if cached.exists():
                return Image.open(cached).convert("RGBA")
        return xnb.decode_xnb((self.xnb_dir / f"{stem}.xnb").read_bytes())

    def tex3d(self, stem: str) -> list[Image.Image]:
        if self.cache_dir:
            cached = sorted((self.cache_dir / "particles3d").glob(f"{stem}_z*.png"))
            if cached:
                return [Image.open(p).convert("RGBA") for p in cached]
        return decode_xnb_texture3d((self.xnb_dir / f"{stem}.xnb").read_bytes())

    @staticmethod
    def cell(img: Image.Image, row: int, col: int, cell_px: int = 32) -> Image.Image:
        return img.crop(
            (col * cell_px, row * cell_px, (col + 1) * cell_px, (row + 1) * cell_px)
        )


def tint_boost(
    img: Image.Image,
    rgb_scale: tuple[float, float, float] = (1.0, 1.0, 1.0),
    premul: bool = False,
) -> Image.Image:
    rgba = np.asarray(img.convert("RGBA"), dtype=np.float32)
    rgb = rgba[..., :3] * np.asarray(rgb_scale, dtype=np.float32)
    if premul:
        rgb *= rgba[..., 3:4] / 255.0
    rgba[..., :3] = np.clip(rgb, 0.0, 255.0)
    return Image.fromarray(rgba.astype(np.uint8), "RGBA")


def save_preview_contact(
    dc6_path: Path,
    out_png: Path,
    palette: FastPalette,
    cols: int = 16,
) -> None:
    """Composite all decoded DC6 frames onto a dark grid contact sheet."""
    data = Path(dc6_path).read_bytes()
    _, _, _, _, directions, per_dir = dc6_verify.read_header(data)
    pointers = dc6_verify.read_pointers(data, directions * per_dir)
    frames = [dc6_verify.decode_frame(data, p, dc6_verify.Palette(palette.path))[0]
              for p in pointers]
    cell = max(max(f.size) for f in frames)
    rows = math.ceil(len(frames) / cols)
    sheet = Image.new("RGBA", (cols * cell, rows * cell), (18, 22, 18, 255))
    for i, frame in enumerate(frames):
        sheet.alpha_composite(frame, ((i % cols) * cell, (i // cols) * cell))
    Path(out_png).parent.mkdir(parents=True, exist_ok=True)
    sheet.convert("RGB").save(out_png)


def _pascal(name: str) -> str:
    return "".join(
        part[:1].upper() + part[1:]
        for part in re.split(r"[^0-9A-Za-z]+", name)
        if part
    )


def emit_vfx_header(out_path: Path, sheets: dict[str, dict]) -> None:
    """Emit src/shared/vfx_sprites.hpp from a {name: {path, frames}} mapping."""
    out = [
        "#pragma once",
        "",
        "#ifndef MAGICKA_SHARED_VFX_SPRITES_HPP",
        "#define MAGICKA_SHARED_VFX_SPRITES_HPP",
        "",
        "#include <cmath>",
        "#include <cstdint>",
        "",
        "namespace magicka::vfx_sprites {",
        "",
        "// DC6 draw modes (Missiles.txt / Overlay modes).",
        "constexpr std::uint8_t kDrawModeTrans50 = 1;",
        "constexpr std::uint8_t kDrawModeTrans75 = 2;",
        "constexpr std::uint8_t kDrawModeAdditive = 3;",
        "constexpr std::uint8_t kDrawModeOpaque = 5;",
        "",
        "struct FrameInfo {",
        "    std::uint16_t width;",
        "    std::uint16_t height;",
        "    std::uint8_t draw_mode;",
        "};",
        "",
    ]
    for name, sheet in sheets.items():
        ident = _pascal(name)
        frames = [
            (f["width"], f["height"], f["draw_mode"]) if isinstance(f, dict) else tuple(f)
            for f in sheet.get("frames", [])
        ]
        if "path" in sheet:
            escaped = str(sheet["path"]).replace("\\", "\\\\")
            out.append(f'constexpr char k{ident}Path[] = "{escaped}";')
        out.append(f"constexpr std::int32_t k{ident}FrameCount = {len(frames)};")
        for gname, (gbase, gcount) in sheet.get("groups", {}).items():
            gident = _pascal(gname)
            out.append(f"constexpr std::int32_t k{gident}Base = {gbase};")
            out.append(f"constexpr std::int32_t k{gident}Count = {gcount};")
        out.append(f"constexpr FrameInfo k{ident}Frames[] = {{")
        for width, height, draw_mode in frames:
            out.append(f"    {{{width}, {height}, {draw_mode}}},")
        out.append("};")
        out.append("")
    out += [
        "// 16 directions in 22.5 degree steps, 0 along +X.",
        "inline int direction_index(float dx, float dy) {",
        "    constexpr float kStep = 3.14159265358979323846f / 8.0f;",
        "    int index = static_cast<int>(std::floor(std::atan2(dy, dx) / kStep + 0.5f));",
        "    return ((index % 16) + 16) % 16;",
        "}",
        "",
        "}  // namespace magicka::vfx_sprites",
        "",
        "#endif  // MAGICKA_SHARED_VFX_SPRITES_HPP",
        "",
    ]
    Path(out_path).parent.mkdir(parents=True, exist_ok=True)
    Path(out_path).write_text("\n".join(out), encoding="utf-8")
