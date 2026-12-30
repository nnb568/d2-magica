"""DCC v6 codec helpers for the MagickaMod asset pipeline.

The byte layout implemented here mirrors Blizzard's ``SOTRLITTNHTH.dcc``
(Diablo II: Lord of Destruction, version 6)::

    header   : u8 magic (0x74), u8 version (6), u8 directions,
               i32 frames/direction, i32 unknown (1), i32 final size,
               u32 direction-offsets[directions]
    direction: u32 out_size_coded, then one LSB-first bitstream with the
               2-bit compression flag, 7 x 4-bit width indices, one
               header per frame, 20-bit x3 stream sizes, the 256-bit
               palette mask and finally the pm / et / rp / pcd streams.

Only uncompressed (``comp_flag == 1``) directions are produced and
consumed.  All multi-bit fields are little endian and packed LSB first.
"""

from __future__ import annotations

import struct

import numpy as np
from PIL import Image

__all__ = [
    "load_palette",
    "quantize_rgba",
    "encode_dcc",
    "make_stub_dcc",
    "verify_dcc",
]

MAGIC = 0x74
VERSION = 6
PALETTE_SIZE = 256
HEADER_STRUCT = "<BBBiii"
HEADER_FIXED_SIZE = struct.calcsize(HEADER_STRUCT)
STREAM_SIZE_MAX = (1 << 20) - 1
FRAME_EXTRA_BYTES = 64
W_TBL = (0, 1, 2, 4, 6, 8, 10, 12, 14, 16, 20, 24, 26, 28, 30, 32)


# ---------------------------------------------------------------------------
# bit level helpers
# ---------------------------------------------------------------------------


class _BitWriter:
    """LSB-first bit accumulator."""

    __slots__ = ("buf", "acc", "nbits")

    def __init__(self) -> None:
        self.buf = bytearray()
        self.acc = 0
        self.nbits = 0

    def write(self, value: int, bits: int) -> None:
        bits = int(bits)
        if bits <= 0:
            return
        self.acc |= (int(value) & ((1 << bits) - 1)) << self.nbits
        self.nbits += bits
        while self.nbits >= 8:
            self.buf.append(self.acc & 0xFF)
            self.acc >>= 8
            self.nbits -= 8

    def write_signed(self, value: int, bits: int) -> None:
        value = int(value)
        bits = int(bits)
        if bits == 0:
            if value != 0:
                raise ValueError("signed value %d does not fit in 0 bits" % value)
            return
        lo = -(1 << (bits - 1))
        hi = (1 << (bits - 1)) - 1
        if not lo <= value <= hi:
            raise ValueError("signed value %d does not fit in %d bits" % (value, bits))
        self.write(value & ((1 << bits) - 1), bits)

    def bit_length(self) -> int:
        return len(self.buf) * 8 + self.nbits

    def value(self) -> int:
        return int.from_bytes(bytes(self.buf), "little") | (self.acc << (len(self.buf) * 8))

    def write_big(self, value: int, bits: int) -> None:
        bits = int(bits)
        value = int(value)
        while bits > 0:
            step = 24 if bits > 24 else bits
            self.write(value & ((1 << step) - 1), step)
            value >>= step
            bits -= step

    def pad_to_byte(self) -> None:
        if self.nbits:
            self.buf.append(self.acc & 0xFF)
            self.acc = 0
            self.nbits = 0

    def getvalue(self) -> bytes:
        if self.nbits:
            self.pad_to_byte()
        return bytes(self.buf)


class _BitReader:
    """LSB-first bit reader with a hard upper bit limit."""

    __slots__ = ("data", "pos", "limit")

    def __init__(self, data: bytes, pos: int = 0, bit_len: int | None = None) -> None:
        self.data = data
        self.pos = int(pos)
        self.limit = len(data) * 8 if bit_len is None else self.pos + int(bit_len)

    def read(self, bits: int) -> int:
        bits = int(bits)
        if bits <= 0:
            return 0
        end = self.pos + bits
        if end > self.limit:
            raise ValueError("bitstream overrun")
        byte = self.pos >> 3
        shift = self.pos & 7
        span = ((end + 7) >> 3) - byte
        chunk = int.from_bytes(self.data[byte:byte + span], "little")
        self.pos = end
        return (chunk >> shift) & ((1 << bits) - 1)

    def read_signed(self, bits: int) -> int:
        bits = int(bits)
        if bits == 0:
            return 0
        value = self.read(bits)
        if value >= (1 << (bits - 1)):
            value -= 1 << bits
        return value

    def read_ints(self, count: int, bits: int) -> np.ndarray:
        count = int(count)
        bits = int(bits)
        if count <= 0:
            return np.zeros(0, dtype=np.int32)
        if bits <= 0:
            return np.zeros(count, dtype=np.int32)
        total = count * bits
        end = self.pos + total
        if end > self.limit:
            raise ValueError("bitstream overrun")
        byte = self.pos >> 3
        shift = self.pos & 7
        span = ((end + 7) >> 3) - byte
        chunk = int.from_bytes(self.data[byte:byte + span], "little") >> shift
        self.pos = end
        mask = (1 << bits) - 1
        if total > 62:
            return np.array(
                [(chunk >> (index * bits)) & mask for index in range(count)],
                dtype=np.int32,
            )
        shifts = (
            np.arange(count, dtype=np.int64) * bits
        )[:, None] + np.arange(bits, dtype=np.int64)[None, :]
        fields = (chunk >> shifts) & 1
        weights = np.int64(1) << np.arange(bits, dtype=np.int64)
        return (fields * weights).sum(axis=1).astype(np.int32)


# ---------------------------------------------------------------------------
# palette / image helpers
# ---------------------------------------------------------------------------


def load_palette(path) -> np.ndarray:
    """Load a 768-byte D2 palette file and return RGB triples, shape (256, 3)."""

    with open(path, "rb") as handle:
        raw = handle.read(PALETTE_SIZE * 3)
    if len(raw) != PALETTE_SIZE * 3:
        raise ValueError(
            "palette %r must be %d bytes, got %d" % (path, PALETTE_SIZE * 3, len(raw))
        )
    triples = np.frombuffer(raw, dtype=np.uint8).reshape(PALETTE_SIZE, 3)
    return np.ascontiguousarray(triples[:, ::-1])


def _as_rgba(img) -> np.ndarray:
    if isinstance(img, np.ndarray):
        arr = img
        if arr.ndim == 2:
            return arr.astype(np.uint8, copy=False)
        if arr.ndim == 3 and arr.shape[2] == 4:
            return arr.astype(np.uint8, copy=False)
        if arr.ndim == 3 and arr.shape[2] == 3:
            alpha = np.full(arr.shape[:2] + (1,), 255, dtype=np.uint8)
            return np.concatenate([arr.astype(np.uint8, copy=False), alpha], axis=2)
        raise ValueError("unsupported image array shape %r" % (arr.shape,))
    return np.asarray(img.convert("RGBA"), dtype=np.uint8)


def quantize_rgba(img, pal_rgb: np.ndarray) -> np.ndarray:
    """Quantize an RGBA image to D2 palette indices.

    Fully transparent pixels (alpha < 128) become index 0, opaque pixels
    become the nearest RGB entry in ``pal_rgb[1:256]`` (Euclidean metric).
    """

    rgba = _as_rgba(img)
    if rgba.ndim == 2:
        return rgba.astype(np.uint8, copy=True)
    alpha = rgba[..., 3]
    height, width = alpha.shape
    out = np.zeros((height, width), dtype=np.uint8)
    opaque = alpha >= 128
    if not opaque.any():
        return out
    palette = np.ascontiguousarray(np.asarray(pal_rgb, dtype=np.int32).reshape(PALETTE_SIZE, 3)[1:])
    if palette.shape[0] == 0:
        raise ValueError("palette must provide at least one colour entry")
    palette_sq = (palette * palette).sum(axis=1)
    ys, xs = np.nonzero(opaque)
    pixels = rgba[ys, xs, :3].astype(np.int32)
    result = np.empty(ys.size, dtype=np.uint8)
    step = 1 << 14
    for start in range(0, ys.size, step):
        block = pixels[start:start + step]
        dist = (
            (block * block).sum(axis=1, keepdims=True)
            + palette_sq[None, :]
            - 2 * (block @ palette.T)
        )
        result[start:start + step] = (np.argmin(dist, axis=1) + 1).astype(np.uint8)
    out[ys, xs] = result
    return out


def _to_indices(img, pal_rgb: np.ndarray) -> np.ndarray:
    if isinstance(img, np.ndarray) and img.ndim == 2:
        return np.ascontiguousarray(img, dtype=np.uint8)
    return quantize_rgba(img, pal_rgb)


# ---------------------------------------------------------------------------
# width / cell geometry helpers
# ---------------------------------------------------------------------------


def _dc6_rle_len(grid: np.ndarray) -> int:
    """Return the DC6 RLE byte length of a (h, w) palette-index grid.

    Rows are scanned left to right.  Transparent (0) runs at the end of a row
    emit nothing; interior transparent runs cost ``ceil(L / 127)`` bytes.
    Opaque runs cost ``sum(1 + chunk)`` over chunks of at most 127 pixels.
    Every row ends with one 0x80 end-of-line byte.
    """

    grid = np.ascontiguousarray(grid, dtype=np.uint8)
    if grid.ndim != 2:
        raise ValueError("dc6 grid must be 2-D")
    height, width = int(grid.shape[0]), int(grid.shape[1])
    total = 0
    for y in range(height):
        row = grid[y]
        x = 0
        while x < width:
            start = x
            transparent = int(row[x]) == 0
            while x < width and (int(row[x]) == 0) == transparent:
                x += 1
            run = x - start
            if transparent:
                if x >= width:
                    break
                total += (run + 126) // 127
            else:
                total += run + (run + 126) // 127
        total += 1
    return total


def _width_index_unsigned(values) -> int:
    values = [int(v) for v in values]
    for index, bits in enumerate(W_TBL):
        limit = (1 << bits) - 1
        if all(0 <= value <= limit for value in values):
            return index
    return len(W_TBL) - 1


def _width_index_signed(values) -> int:
    values = [int(v) for v in values]
    for index, bits in enumerate(W_TBL):
        if bits == 0:
            if all(value == 0 for value in values):
                return index
            continue
        lo = -(1 << (bits - 1))
        hi = (1 << (bits - 1)) - 1
        if all(lo <= value <= hi for value in values):
            return index
    return len(W_TBL) - 1


def _buf_cells(size: int) -> list[int]:
    size = int(size)
    if size <= 0:
        return []
    count = (size + 3) // 4
    if count <= 0:
        return []
    return [4] * (count - 1) + [size - 4 * (count - 1)]


def _frame_cells(offset: int, size: int) -> list[int]:
    offset = int(offset)
    size = int(size)
    if size <= 0:
        return []
    first = 4 - (offset % 4)
    if size <= first:
        return [size]
    rem = size - first
    if rem == 1:
        return [first + 1]
    cells = [first]
    while rem > 0:
        take = 5 if rem == 5 else min(4, rem)
        cells.append(take)
        rem -= take
    return cells


# ---------------------------------------------------------------------------
# per-cell colour reduction
# ---------------------------------------------------------------------------


def _reduce_cell(block: np.ndarray, local_rgb: np.ndarray, zero_local):
    """Map a cell's local palette indices onto at most four local colours."""

    indices = np.asarray(block, dtype=np.int32).ravel()
    palette_len = int(local_rgb.shape[0])
    counts = np.bincount(indices, minlength=palette_len)
    order = sorted(
        (int(index) for index in np.nonzero(counts)[0]),
        key=lambda index: (-int(counts[index]), index),
    )
    keep: list[int] = []
    if zero_local is not None and counts[zero_local] > 0:
        keep.append(int(zero_local))
    for index in order:
        if len(keep) >= 4:
            break
        if index in keep:
            continue
        keep.append(index)
    if not keep:
        keep = [0]
    keep = keep[:4]
    mapping: dict[int, int] = {}
    kept_rgb = local_rgb[keep]
    for index in order:
        if index in keep:
            mapping[index] = index
            continue
        colour = local_rgb[index]
        dist = ((kept_rgb - colour) ** 2).sum(axis=1)
        mapping[index] = keep[int(np.argmin(dist))]
    reduced = np.fromiter(
        (mapping[int(value)] for value in indices), dtype=np.int32, count=indices.size
    )
    unique = sorted({int(value) for value in reduced})
    return reduced, unique


def _write_cell_pixels(writer: _BitWriter, new_p: list[int], reduced: np.ndarray) -> None:
    if new_p[0] == new_p[1]:
        return
    positions: dict[int, int] = {}
    for index, value in enumerate(new_p):
        positions.setdefault(value, index)
    if new_p[1] == new_p[2]:
        for value in reduced.tolist():
            writer.write(positions[value], 1)
        return
    for value in reduced.tolist():
        writer.write(positions[value], 2)


class _FrameInfo:
    __slots__ = ("w", "h", "xoff", "yoff", "sub", "loc", "coded_bytes")

    def __init__(self, w: int, h: int, xoff: int, yoff: int, sub: np.ndarray) -> None:
        self.w = int(w)
        self.h = int(h)
        self.xoff = int(xoff)
        self.yoff = int(yoff)
        self.sub = sub
        self.loc = None
        self.coded_bytes = self.w * self.h + self.h + FRAME_EXTRA_BYTES


class _FrameHeader:
    __slots__ = ("w", "h", "xoff", "yoff", "coded_bytes")

    def __init__(self, w: int, h: int, xoff: int, yoff: int, coded_bytes: int) -> None:
        self.w = int(w)
        self.h = int(h)
        self.xoff = int(xoff)
        self.yoff = int(yoff)
        self.coded_bytes = int(coded_bytes)


# ---------------------------------------------------------------------------
# encoder
# ---------------------------------------------------------------------------


def _encode_direction(frames, pal_rgb: np.ndarray, pivot_x: int, pivot_y: int) -> bytes:
    infos: list[_FrameInfo] = []
    for quant in frames:
        quant = np.ascontiguousarray(quant, dtype=np.uint8)
        ys, xs = np.nonzero(quant)
        if ys.size == 0:
            infos.append(
                _FrameInfo(1, 1, 0, 0, np.zeros((1, 1), dtype=np.uint8))
            )
            continue
        xmin = int(xs.min())
        xmax = int(xs.max()) + 1
        ymin = int(ys.min())
        ymax = int(ys.max()) + 1
        infos.append(
            _FrameInfo(
                xmax - xmin,
                ymax - ymin,
                xmin - pivot_x,
                ymax - pivot_y,
                quant[ymin:ymax, xmin:xmax],
            )
        )

    dxmin = min(frame.xoff for frame in infos)
    dxmax = max(frame.xoff + frame.w for frame in infos)
    dymin = min(frame.yoff - frame.h for frame in infos)
    dymax = max(frame.yoff for frame in infos)

    used = np.zeros(PALETTE_SIZE, dtype=bool)
    used[0] = True
    for frame in infos:
        used[np.unique(frame.sub)] = True
    local_pal = np.nonzero(used)[0].astype(np.uint8)
    local_rgb = np.ascontiguousarray(np.asarray(pal_rgb, dtype=np.int32)[local_pal])
    zero_local = 0 if used[0] else None

    remap = np.zeros(PALETTE_SIZE, dtype=np.int32)
    remap[local_pal.astype(np.int32)] = np.arange(local_pal.size, dtype=np.int32)
    for frame in infos:
        frame.loc = remap[frame.sub]

    nb_w = len(_buf_cells(dxmax - dxmin))
    nb_h = len(_buf_cells(dymax - dymin))
    cell_buf: list[list[int] | None] = [None] * (nb_w * nb_h)

    pm = _BitWriter()
    et = _BitWriter()
    rp = _BitWriter()
    pcd = _BitWriter()

    for frame in infos:
        rx0 = frame.xoff - dxmin
        ry0 = (frame.yoff - frame.h) - dymin
        xcells = _frame_cells(rx0, frame.w)
        ycells = _frame_cells(ry0, frame.h)
        bx0 = rx0 // 4
        by0 = ry0 // 4
        frame_grid = np.zeros((frame.h, frame.w), dtype=np.uint8)
        py = 0
        for cy, ch in enumerate(ycells):
            px = 0
            for cx, cw in enumerate(xcells):
                slot = (by0 + cy) * nb_w + (bx0 + cx)
                if not 0 <= slot < len(cell_buf):
                    raise ValueError("cell index out of range")
                if cell_buf[slot] is not None:
                    pm.write(0xF, 4)
                et.write(1, 1)
                block = frame.loc[py:py + ch, px:px + cw]
                reduced, unique = _reduce_cell(block, local_rgb, zero_local)
                if not unique:
                    raise ValueError("empty cell")
                nz = [value for value in unique if value != 0]
                if not nz:
                    rp_values = [0]
                    new_p = [0, 0, 0, 0]
                elif len(nz) < 4:
                    rp_values = list(reversed(nz)) + [nz[0]]
                    new_p = nz + [0] * (4 - len(nz))
                else:
                    rp_values = list(reversed(nz))
                    new_p = list(nz)
                for value in rp_values:
                    rp.write(value, 8)
                cell_buf[slot] = new_p
                _write_cell_pixels(pcd, new_p, reduced)
                frame_grid[py:py + ch, px:px + cw] = local_pal[reduced].reshape(ch, cw)
                px += cw
            py += ch
        frame.coded_bytes = _dc6_rle_len(frame_grid)

    width_idx = (
        _width_index_unsigned([0]),
        _width_index_unsigned([frame.w for frame in infos]),
        _width_index_unsigned([frame.h for frame in infos]),
        _width_index_signed([frame.xoff for frame in infos]),
        _width_index_signed([frame.yoff for frame in infos]),
        _width_index_unsigned([0]),
        _width_index_unsigned([frame.coded_bytes for frame in infos]),
    )
    widths = [W_TBL[index] for index in width_idx]

    for stream, name in ((pm, "pm"), (et, "et"), (rp, "rp")):
        if stream.bit_length() > STREAM_SIZE_MAX:
            raise ValueError("%s stream too large" % name)

    outsize = sum(frame.coded_bytes + 35 for frame in infos)

    writer = _BitWriter()
    writer.write(outsize, 32)
    writer.write(1, 2)
    for index in width_idx:
        writer.write(index, 4)
    for frame in infos:
        writer.write(0, widths[0])
        writer.write(frame.w, widths[1])
        writer.write(frame.h, widths[2])
        writer.write_signed(frame.xoff, widths[3])
        writer.write_signed(frame.yoff, widths[4])
        writer.write(0, widths[5])
        writer.write(frame.coded_bytes, widths[6])
        writer.write(0, 1)
    writer.write(pm.bit_length(), 20)
    writer.write(et.bit_length(), 20)
    writer.write(rp.bit_length(), 20)
    for flag in used:
        writer.write(1 if flag else 0, 1)
    for stream in (pm, et, rp, pcd):
        writer.write_big(stream.value(), stream.bit_length())
    writer.pad_to_byte()
    return writer.getvalue(), outsize


def encode_dcc(
    dir_frames: list[list[Image.Image]],
    pal_rgb: np.ndarray,
    pivot_x: float,
    pivot_y: float,
) -> bytes:
    """Encode nested direction/frame images into DCC v6 bytes."""

    if not dir_frames:
        raise ValueError("at least one direction is required")
    frames_per_dir = len(dir_frames[0])
    if frames_per_dir <= 0:
        raise ValueError("at least one frame per direction is required")
    palette = np.asarray(pal_rgb, dtype=np.uint8)
    if palette.shape != (PALETTE_SIZE, 3):
        raise ValueError("palette must have shape (256, 3)")

    pivot_x = int(round(float(pivot_x)))
    pivot_y = int(round(float(pivot_y)))

    cache: dict[int, np.ndarray] = {}
    quantized: list[list[np.ndarray]] = []
    for frames in dir_frames:
        if len(frames) != frames_per_dir:
            raise ValueError("all directions must hold the same frame count")
        row = []
        for image in frames:
            key = id(image)
            indices = cache.get(key)
            if indices is None:
                indices = _to_indices(image, palette)
                cache[key] = indices
            row.append(indices)
        quantized.append(row)

    encoded = [
        _encode_direction(frames, palette, pivot_x, pivot_y) for frames in quantized
    ]
    blobs = [item[0] for item in encoded]
    outsizes = [item[1] for item in encoded]

    ndirs = len(blobs)
    header_size = HEADER_FIXED_SIZE + 4 * ndirs
    offsets = []
    position = header_size
    for blob in blobs:
        offsets.append(position)
        position += len(blob)
    final_dc6_size = 24 + 4 * ndirs * frames_per_dir + sum(outsizes)

    header = struct.pack(
        HEADER_STRUCT, MAGIC, VERSION, ndirs, frames_per_dir, 1, final_dc6_size
    ) + struct.pack("<%dI" % ndirs, *offsets)
    return header + b"".join(blobs)


def make_stub_dcc(ndirs: int, fpd: int) -> bytes:
    """Build a DCC with one 1x1 transparent frame for every direction/frame."""

    ndirs = int(ndirs)
    fpd = int(fpd)
    if ndirs < 1 or fpd < 1:
        raise ValueError("ndirs and fpd must be positive")
    image = Image.new("RGBA", (1, 1), (0, 0, 0, 0))
    palette = np.zeros((PALETTE_SIZE, 3), dtype=np.uint8)
    return encode_dcc([[image for _ in range(fpd)] for _ in range(ndirs)], palette, 0, 0)


# ---------------------------------------------------------------------------
# verifier / decoder
# ---------------------------------------------------------------------------


def _decode_direction(data: bytes, offset: int, end_offset: int, fpd: int):
    if end_offset <= offset or end_offset > len(data):
        raise AssertionError("direction block has invalid bounds")
    base_bit = offset * 8
    end_bit = end_offset * 8
    if base_bit + 32 > end_bit:
        raise AssertionError("direction block is too small")

    outsize = struct.unpack_from("<I", data, offset)[0]
    reader = _BitReader(data, base_bit + 32, end_bit - base_bit - 32)

    if reader.read(2) != 1:
        raise AssertionError("compression flag must be 1 (uncompressed)")
    widths = [W_TBL[reader.read(4)] for _ in range(7)]

    frames: list[_FrameHeader] = []
    for _ in range(fpd):
        var0 = reader.read(widths[0])
        width = reader.read(widths[1])
        height = reader.read(widths[2])
        xoff = reader.read_signed(widths[3])
        yoff = reader.read_signed(widths[4])
        opt = reader.read(widths[5])
        coded_bytes = reader.read(widths[6])
        trailer = reader.read(1)
        if var0 or opt or trailer:
            raise AssertionError("unexpected non-zero frame header field")
        if width < 1 or height < 1:
            raise AssertionError("frame width/height must be positive")
        frames.append(_FrameHeader(width, height, xoff, yoff, coded_bytes))

    pm_size = reader.read(20)
    et_size = reader.read(20)
    rp_size = reader.read(20)
    mask = reader.read_ints(PALETTE_SIZE, 1).astype(bool)
    if not mask.any():
        raise AssertionError("direction palette mask is empty")
    local_pal = np.nonzero(mask)[0].astype(np.uint8)

    pm_start = reader.pos
    pm = _BitReader(data, pm_start, pm_size)
    et_start = pm_start + pm_size
    et = _BitReader(data, et_start, et_size)
    rp_start = et_start + et_size
    rp = _BitReader(data, rp_start, rp_size)
    pcd_start = rp_start + rp_size
    if pcd_start > end_bit:
        raise AssertionError("stream sizes exceed the direction block")
    pcd = _BitReader(data, pcd_start, end_bit - pcd_start)

    dxmin = min(frame.xoff for frame in frames)
    dxmax = max(frame.xoff + frame.w for frame in frames)
    dymin = min(frame.yoff - frame.h for frame in frames)
    dymax = max(frame.yoff for frame in frames)
    canvas_w = dxmax - dxmin
    canvas_h = dymax - dymin
    nb_w = len(_buf_cells(canvas_w))
    nb_h = len(_buf_cells(canvas_h))
    cell_buf: list[list[int] | None] = [None] * (nb_w * nb_h)

    opaque = 0
    images = []
    for frame in frames:
        canvas = np.zeros((canvas_h, canvas_w), dtype=np.uint8)
        rx0 = frame.xoff - dxmin
        ry0 = (frame.yoff - frame.h) - dymin
        if rx0 < 0 or ry0 < 0 or rx0 + frame.w > canvas_w or ry0 + frame.h > canvas_h:
            raise AssertionError("frame lies outside the direction box")
        xcells = _frame_cells(rx0, frame.w)
        ycells = _frame_cells(ry0, frame.h)
        bx0 = rx0 // 4
        by0 = ry0 // 4
        py = 0
        for cy, ch in enumerate(ycells):
            px = 0
            for cx, cw in enumerate(xcells):
                slot = (by0 + cy) * nb_w + (bx0 + cx)
                if not 0 <= slot < len(cell_buf):
                    raise AssertionError("cell index out of range")
                if cell_buf[slot] is not None:
                    if pm.read(4) != 0xF:
                        raise AssertionError("cell mask mismatch")
                if et.read(1) != 1:
                    raise AssertionError("encode type mismatch")
                read_vals: list[int] = []
                last_pixel = 0
                while len(read_vals) < 4:
                    value = rp.read(8)
                    if value == last_pixel:
                        break
                    last_pixel = value
                    read_vals.append(value)
                if not read_vals:
                    new_p = [0, 0, 0, 0]
                else:
                    new_p = list(reversed(read_vals)) + [0] * (4 - len(read_vals))
                cell_buf[slot] = new_p
                if new_p[0] == new_p[1]:
                    picks = np.zeros(cw * ch, dtype=np.int32)
                else:
                    mode = 1 if new_p[1] == new_p[2] else 2
                    picks = pcd.read_ints(cw * ch, mode)
                    if picks.size and int(picks.max()) > 3:
                        raise AssertionError("pixel palette index out of range")
                lookup = np.asarray(new_p, dtype=np.int32)[picks]
                block = local_pal[lookup].reshape(ch, cw)
                canvas[ry0 + py:ry0 + py + ch, rx0 + px:rx0 + px + cw] = block
                px += cw
            py += ch
        frame_grid = canvas[ry0:ry0 + frame.h, rx0:rx0 + frame.w]
        if frame.coded_bytes != _dc6_rle_len(frame_grid):
            raise AssertionError("frame coded_bytes %d != dc6 rle %d" % (
                frame.coded_bytes, _dc6_rle_len(frame_grid)))
        opaque += int(np.count_nonzero(canvas))
        images.append(canvas)

    if pm.pos - pm_start != pm_size:
        raise AssertionError("pm stream remainder is not exactly 0 bits")
    if et.pos - et_start != et_size:
        raise AssertionError("et stream remainder is not exactly 0 bits")
    if rp.pos - rp_start != rp_size:
        raise AssertionError("rp stream remainder is not exactly 0 bits")
    padding = (end_bit - pcd_start) - (pcd.pos - pcd_start)
    if not 0 <= padding <= 7:
        raise AssertionError("pcd padding is not in the 0..7 bit range")
    if padding and pcd.read(padding) != 0:
        raise AssertionError("pcd padding bits are set")
    if outsize != sum(frame.coded_bytes + 35 for frame in frames):
        raise AssertionError("out_size_coded mismatch")

    return opaque, images, outsize


def verify_dcc(data: bytes) -> dict:
    """Decode every direction of ``data`` and return summary information."""

    if not isinstance(data, (bytes, bytearray, memoryview)):
        raise TypeError("dcc payload must be a bytes-like object")
    payload = bytes(data)
    if len(payload) < HEADER_FIXED_SIZE:
        raise AssertionError("dcc payload is too small")

    magic, version, ndirs, fpd, _unknown, total = struct.unpack_from(
        HEADER_STRUCT, payload, 0
    )
    if magic != MAGIC:
        raise AssertionError("bad magic 0x%02X" % magic)
    if version != VERSION:
        raise AssertionError("bad version %d" % version)
    if ndirs < 1 or fpd < 1:
        raise AssertionError("bad direction / frame counts")
    table_size = 4 * ndirs
    if len(payload) < HEADER_FIXED_SIZE + table_size:
        raise AssertionError("truncated direction offset table")
    offsets = list(struct.unpack_from("<%dI" % ndirs, payload, HEADER_FIXED_SIZE))
    header_end = HEADER_FIXED_SIZE + table_size

    opaque = 0
    sum_outsize = 0
    for index, offset in enumerate(offsets):
        end = offsets[index + 1] if index + 1 < ndirs else len(payload)
        if offset < header_end or end <= offset or end > len(payload):
            raise AssertionError("direction %d has invalid offsets" % index)
        count, _images, outsize = _decode_direction(payload, offset, end, fpd)
        opaque += count
        sum_outsize += outsize
    expected_total = 24 + 4 * ndirs * fpd + sum_outsize
    if total != expected_total:
        raise AssertionError("final_dc6_size %d != expected %d" % (total, expected_total))

    return {
        "dirs": ndirs,
        "fpd": fpd,
        "opaque_pixels": opaque,
        "frames": ndirs * fpd,
    }
