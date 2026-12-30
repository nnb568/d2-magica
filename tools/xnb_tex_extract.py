#!/usr/bin/env python3
"""Extract Texture2D images from XNA 3.1/4.0 XNB files."""

from __future__ import annotations

import argparse
import json
import struct
import sys
from pathlib import Path

from PIL import Image


class XNBError(ValueError):
    pass


class Reader:
    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0

    def take(self, size: int) -> bytes:
        if size < 0 or self.pos + size > len(self.data):
            raise XNBError("unexpected end of XNB data")
        result = self.data[self.pos:self.pos + size]
        self.pos += size
        return result

    def u8(self) -> int:
        return self.take(1)[0]

    def i32(self) -> int:
        return struct.unpack("<i", self.take(4))[0]

    def u32(self) -> int:
        return struct.unpack("<I", self.take(4))[0]

    def varint(self) -> int:
        value = shift = 0
        for _ in range(5):
            byte = self.u8()
            value |= (byte & 0x7f) << shift
            if not byte & 0x80:
                return value
            shift += 7
        raise XNBError("invalid 7-bit integer")

    def string(self) -> str:
        try:
            return self.take(self.varint()).decode("utf-8")
        except UnicodeDecodeError as exc:
            raise XNBError("invalid UTF-8 type reader name") from exc


class LZXBits:
    """LZX's MSB-first bit stream stored in little-endian 16-bit words."""

    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0
        self.word = 0
        self.left = 0

    def bits(self, count: int) -> int:
        result = 0
        while count:
            if not self.left:
                if self.pos + 2 > len(self.data):
                    raise XNBError("truncated LZX bitstream")
                self.word = int.from_bytes(self.data[self.pos:self.pos + 2], "little")
                self.pos += 2
                self.left = 16
            take = min(count, self.left)
            result = (result << take) | ((self.word >> (self.left - take)) & ((1 << take) - 1))
            self.left -= take
            count -= take
        return result

    def align(self) -> None:
        self.left = 0

    def raw(self, count: int) -> bytes:
        self.align()
        if self.pos + count > len(self.data):
            raise XNBError("truncated LZX uncompressed block")
        result = self.data[self.pos:self.pos + count]
        self.pos += count
        return result


def huffman(lengths: list[int]) -> dict[tuple[int, int], int]:
    max_len = max(lengths, default=0)
    if max_len > 16:
        raise XNBError("invalid LZX Huffman code length")
    counts = [0] * (max_len + 1)
    for length in lengths:
        if length:
            counts[length] += 1
    code = 0
    next_code = [0] * (max_len + 1)
    for bits in range(1, max_len + 1):
        code = (code + counts[bits - 1]) << 1
        next_code[bits] = code
    table = {}
    for symbol, length in enumerate(lengths):
        if length:
            table[(length, next_code[length])] = symbol
            next_code[length] += 1
    return table


def hdecode(bits: LZXBits, table: dict[tuple[int, int], int]) -> int:
    code = 0
    max_len = max((length for length, _ in table), default=0)
    for length in range(1, max_len + 1):
        code = (code << 1) | bits.bits(1)
        symbol = table.get((length, code))
        if symbol is not None:
            return symbol
    raise XNBError("invalid LZX Huffman code")


def _position_tables(window_bits: int) -> tuple[list[int], list[int]]:
    slots = window_bits * 2
    extra = [0, 0, 0, 0]
    for slot in range(4, slots):
        extra.append((slot // 2) - 1)
    base = [0] * slots
    for slot in range(1, slots):
        base[slot] = base[slot - 1] + (1 << extra[slot - 1])
    return extra, base


class LZXDecoder:
    # XNB uses a 64 KiB window (16 bits), unlike the 32 KiB CAB default.
    WINDOW_BITS = 16

    def __init__(self):
        self.window = bytearray(1 << self.WINDOW_BITS)
        self.window_mask = len(self.window) - 1
        self.window_pos = 0
        self.r0 = self.r1 = self.r2 = 1
        self.extra_bits, self.position_base = _position_tables(self.WINDOW_BITS)
        self.main_symbols = 256 + len(self.extra_bits) * 8
        self.length_symbols = 249
        # Extra slots absorb code-length runs that overshoot the tree, as liblzx does.
        self.main_lengths = [0] * (self.main_symbols + 64)
        self.length_lengths = [0] * (self.length_symbols + 64)
        self.block_type = 0
        self.block_length = 0
        self.block_remaining = 0
        self.header_read = False
        self.main_tree: dict[tuple[int, int], int] = {}
        self.length_tree: dict[tuple[int, int], int] = {}
        self.aligned_tree: dict[tuple[int, int], int] = {}

    @staticmethod
    def _read_lengths(bits: LZXBits, lengths: list[int], first: int, last: int) -> None:
        pretree = huffman([bits.bits(4) for _ in range(20)])
        index = first
        while index < last:
            symbol = hdecode(bits, pretree)
            if symbol == 17:
                run = bits.bits(4) + 4
                new_length = 0
            elif symbol == 18:
                run = bits.bits(5) + 20
                new_length = 0
            elif symbol == 19:
                run = bits.bits(1) + 4
                delta = hdecode(bits, pretree)
                new_length = (lengths[index] - delta + 17) % 17
            else:
                run = 1
                new_length = (lengths[index] - symbol + 17) % 17
            if index + run > len(lengths):
                raise XNBError("LZX code-length run exceeds tree")
            lengths[index:index + run] = [new_length] * run
            index += run

    def _block_header(self, bits: LZXBits) -> None:
        self.block_type = bits.bits(3)
        self.block_length = self.block_remaining = bits.bits(16) << 8 | bits.bits(8)
        if not self.block_remaining:
            raise XNBError("empty LZX block")
        if self.block_type == 2:
            self.aligned_tree = huffman([bits.bits(3) for _ in range(8)])
        elif self.block_type not in (1, 3):
            raise XNBError(f"unsupported LZX block type {self.block_type}")
        if self.block_type in (1, 2):
            self._read_lengths(bits, self.main_lengths, 0, 256)
            self._read_lengths(bits, self.main_lengths, 256, self.main_symbols)
            self.main_tree = huffman(self.main_lengths[:self.main_symbols])
            self._read_lengths(bits, self.length_lengths, 0, self.length_symbols)
            self.length_tree = huffman(self.length_lengths[:self.length_symbols])
        else:
            bits.align()
            self.r0, self.r1, self.r2 = struct.unpack("<III", bits.raw(12))

    def _decode_run(self, bits: LZXBits, this_run: int) -> None:
        window = self.window
        mask = self.window_mask
        pos = self.window_pos
        consumed = 0
        while consumed < this_run:
            symbol = hdecode(bits, self.main_tree)
            if symbol < 256:
                window[pos] = symbol
                pos = (pos + 1) & mask
                consumed += 1
                continue

            match = symbol - 256
            length = match & 7
            slot = match >> 3
            if length == 7:
                length += hdecode(bits, self.length_tree)
            length += 2
            if slot == 0:
                offset = self.r0
            elif slot == 1:
                offset = self.r1
                self.r1, self.r0 = self.r0, offset
            elif slot == 2:
                offset = self.r2
                self.r2, self.r0 = self.r0, offset
            else:
                extra = self.extra_bits[slot]
                offset = self.position_base[slot] - 2
                if self.block_type == 2 and extra >= 3:
                    offset += (bits.bits(extra - 3) << 3) + hdecode(bits, self.aligned_tree)
                elif extra:
                    offset += bits.bits(extra)
                else:
                    offset = 1
                self.r2, self.r1, self.r0 = self.r1, self.r0, offset
            if offset <= 0 or offset > len(window):
                raise XNBError(f"invalid LZX match offset {offset}")
            for _ in range(length):
                value = window[(pos - offset) & mask]
                window[pos] = value
                pos = (pos + 1) & mask
            consumed += length
        self.window_pos = pos

    def _frame_output(self, size: int) -> bytes:
        end = self.window_pos
        if end >= size:
            return bytes(self.window[end - size:end])
        return bytes(self.window[len(self.window) - (size - end):]) + bytes(self.window[:end])

    def decompress_frame(self, data: bytes, output_size: int) -> bytes:
        bits = LZXBits(data)
        if not self.header_read:
            # The Intel E8 header appears once per stream, not once per frame.
            self.header_read = True
            if bits.bits(1):
                bits.bits(16)
                bits.bits(16)

        togo = output_size
        while togo > 0:
            if not self.block_remaining:
                self._block_header(bits)
            amount = min(self.block_remaining, togo)
            self.block_remaining -= amount
            togo -= amount
            if self.block_type == 3:
                for byte in bits.raw(amount):
                    self.window[self.window_pos] = byte
                    self.window_pos = (self.window_pos + 1) & self.window_mask
                if not self.block_remaining and self.block_length & 1:
                    bits.raw(1)  # Uncompressed blocks are padded to a word boundary.
            else:
                self._decode_run(bits, amount)
        return self._frame_output(output_size)


def decompress_xnb_lzx(data: bytes) -> bytes:
    reader = Reader(data)
    expected = reader.u32()
    decoder = LZXDecoder()
    result = bytearray()
    while len(result) < expected:
        first = reader.u8()
        if first == 0xff:
            frame_size = (reader.u8() << 8) | reader.u8()
            block_size = (reader.u8() << 8) | reader.u8()
        else:
            frame_size, block_size = 0x8000, (first << 8) | reader.u8()
        if not frame_size or not block_size:
            break
        if frame_size > expected - len(result):
            raise XNBError("invalid XNB LZX chunk sizes")
        result.extend(decoder.decompress_frame(reader.take(block_size), frame_size))
    if len(result) != expected:
        raise XNBError("XNB LZX output size mismatch")
    return bytes(result)


def _decode_color(data: bytes, width: int, height: int, xna4: bool) -> Image.Image:
    expected = width * height * 4
    if len(data) != expected:
        raise XNBError(f"Color mip has {len(data)} bytes; expected {expected}")
    image = Image.frombytes("RGBA", (width, height), data)
    if not xna4:
        r, g, b, a = image.split()
        image = Image.merge("RGBA", (b, g, r, a))
    return image


def _decode_dxt(data: bytes, width: int, height: int, fmt: int) -> Image.Image:
    block_bytes = 8 if fmt == 4 else 16
    blocks_x, blocks_y = (width + 3) // 4, (height + 3) // 4
    expected = blocks_x * blocks_y * block_bytes
    if len(data) != expected:
        raise XNBError(f"DXT mip has {len(data)} bytes; expected {expected}")
    pixels = bytearray(width * height * 4)
    pos = 0

    def color565(value: int) -> tuple[int, int, int]:
        r = ((value >> 11) & 31) * 255 // 31
        g = ((value >> 5) & 63) * 255 // 63
        b = (value & 31) * 255 // 31
        return r, g, b

    def put_block(bx: int, by: int, colors: list[tuple[int, int, int, int]]) -> None:
        for py in range(4):
            y = by * 4 + py
            if y >= height:
                continue
            for px in range(4):
                x = bx * 4 + px
                if x < width:
                    off = (y * width + x) * 4
                    pixels[off:off + 4] = bytes(colors[py * 4 + px])

    for by in range(blocks_y):
        for bx in range(blocks_x):
            if fmt == 4:
                c0, c1, indices = struct.unpack_from("<HHI", data, pos)
                pos += 8
                rgb0, rgb1 = color565(c0), color565(c1)
                palette = [(*rgb0, 255), (*rgb1, 255)]
                if fmt != 4 or c0 > c1:
                    palette += [tuple((2 * rgb0[i] + rgb1[i]) // 3 for i in range(3)) + (255,),
                                tuple((rgb0[i] + 2 * rgb1[i]) // 3 for i in range(3)) + (255,)]
                else:
                    palette += [tuple((rgb0[i] + rgb1[i]) // 2 for i in range(3)) + (255,), (0, 0, 0, 0)]
                colors = [palette[(indices >> (2 * i)) & 3] for i in range(16)]
            else:
                if fmt == 5:  # DXT3 explicit 4-bit alpha
                    alpha_bits = int.from_bytes(data[pos:pos + 8], "little")
                    c0, c1, indices = struct.unpack_from("<HHI", data, pos + 8)
                    pos += 16
                    alphas = [((alpha_bits >> (4 * i)) & 15) * 17 for i in range(16)]
                else:  # DXT5 interpolated alpha
                    a0, a1 = data[pos], data[pos + 1]
                    alpha_bits = int.from_bytes(data[pos + 2:pos + 8], "little")
                    c0, c1, indices = struct.unpack_from("<HHI", data, pos + 8)
                    pos += 16
                    if a0 > a1:
                        alpha_palette = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                    else:
                        alpha_palette = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]
                    alphas = [alpha_palette[(alpha_bits >> (3 * i)) & 7] for i in range(16)]
                rgb0, rgb1 = color565(c0), color565(c1)
                palette = [(*rgb0, 255), (*rgb1, 255)]
                if fmt != 4 or c0 > c1:
                    palette += [tuple((2 * rgb0[i] + rgb1[i]) // 3 for i in range(3)) + (255,),
                                tuple((rgb0[i] + 2 * rgb1[i]) // 3 for i in range(3)) + (255,)]
                else:
                    palette += [tuple((rgb0[i] + rgb1[i]) // 2 for i in range(3)) + (255,), (0, 0, 0, 255)]
                colors = []
                for i in range(16):
                    r, g, b, _ = palette[(indices >> (2 * i)) & 3]
                    colors.append((r, g, b, alphas[i]))
            put_block(bx, by, colors)
    return Image.frombytes("RGBA", (width, height), bytes(pixels))


def decode_xnb(data: bytes) -> Image.Image:
    if len(data) < 10 or data[:3] != b"XNB":
        raise XNBError("not an XNB file")
    platform, version, flags = data[3], data[4], data[5]
    if version not in (4, 5):
        raise XNBError(f"unsupported XNB version {version}; expected 4 or 5")
    file_size = struct.unpack_from("<I", data, 6)[0]
    if file_size > len(data):
        raise XNBError("XNB header declares a larger file than provided")
    payload = data[10:file_size]
    if flags & 0x80:
        payload = decompress_xnb_lzx(payload)
    reader = Reader(payload)
    reader_count = reader.varint()
    if reader_count > 4096:
        raise XNBError("unreasonable XNB type-reader count")
    readers = []
    for _ in range(reader_count):
        readers.append((reader.string(), reader.i32()))
    shared_count = reader.varint()
    if shared_count:
        raise XNBError(f"Texture2D has {shared_count} shared resources; unsupported")
    root_index = reader.varint()
    if root_index == 0 or root_index > len(readers):
        raise XNBError("invalid root type-reader index")
    if "Texture2DReader" not in readers[root_index - 1][0]:
        raise XNBError(f"root object is not Texture2D ({readers[root_index - 1][0]})")
    fmt, width, height, mip_count = reader.i32(), reader.i32(), reader.i32(), reader.i32()
    if width <= 0 or height <= 0 or mip_count <= 0:
        raise XNBError("invalid Texture2D dimensions or mip count")
    image_data = None
    mip_width, mip_height = width, height
    for mip in range(mip_count):
        size = reader.i32()
        if size < 0:
            raise XNBError("negative Texture2D mip size")
        pixels = reader.take(size)
        if mip == 0:
            image_data = pixels
        mip_width, mip_height = max(1, mip_width // 2), max(1, mip_height // 2)
    assert image_data is not None
    if version == 4:
        fmt = {1: 0, 28: 4, 30: 5, 32: 6}.get(fmt, fmt)
    if fmt == 0:
        return _decode_color(image_data, width, height, version == 5)
    if fmt in (4, 5, 6):
        return _decode_dxt(image_data, width, height, fmt)
    raise XNBError(f"unsupported Texture2D surface format {fmt}")


def _sprite_items(spec):
    if isinstance(spec, dict) and isinstance(spec.get("sprites"), list):
        spec = spec["sprites"]
    if isinstance(spec, dict):
        items = spec.items()
    elif isinstance(spec, list):
        items = ((item.get("name"), item) for item in spec if isinstance(item, dict))
    else:
        raise XNBError("sprites JSON must be an object or array")
    for name, value in items:
        if not isinstance(name, str) or not name:
            raise XNBError("each sprite needs a non-empty name")
        rect = value.get("rect") if isinstance(value, dict) else value
        if isinstance(rect, str):
            parts = rect.split()
        elif isinstance(rect, (list, tuple)):
            parts = rect
        else:
            raise XNBError(f"sprite {name!r} rect must be 'x y w h'")
        try:
            x, y, w, h = map(int, parts)
        except (TypeError, ValueError) as exc:
            raise XNBError(f"invalid rect for sprite {name!r}") from exc
        yield name, (x, y, w, h)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="input XNB file")
    parser.add_argument("--output", type=Path, help="output PNG path")
    parser.add_argument("--out-dir", type=Path, help="directory for grid frames and sprites")
    parser.add_argument("--grid", nargs=2, type=int, metavar=("COLS", "ROWS"))
    parser.add_argument("--sprites-json", type=Path, help="JSON mapping sprite names to rectangles")
    args = parser.parse_args(argv)

    try:
        image = decode_xnb(args.input.read_bytes())
        output = args.output or ((args.out_dir / args.input.with_suffix(".png").name)
                                 if args.out_dir else args.input.with_suffix(".png"))
        output.parent.mkdir(parents=True, exist_ok=True)
        image.save(output, "PNG")

        out_dir = args.out_dir or output.parent
        if args.grid:
            cols, rows = args.grid
            if cols <= 0 or rows <= 0 or image.width % cols or image.height % rows:
                raise XNBError("grid must be positive and evenly divide the image dimensions")
            out_dir.mkdir(parents=True, exist_ok=True)
            frame_w, frame_h = image.width // cols, image.height // rows
            for index in range(cols * rows):
                x, y = (index % cols) * frame_w, (index // cols) * frame_h
                image.crop((x, y, x + frame_w, y + frame_h)).save(
                    out_dir / f"{output.stem}_{index:03d}.png", "PNG")

        if args.sprites_json:
            spec = json.loads(args.sprites_json.read_text(encoding="utf-8"))
            out_dir.mkdir(parents=True, exist_ok=True)
            for name, (x, y, w, h) in _sprite_items(spec):
                if (
                    not isinstance(name, str)
                    or not name
                    or name in (".", "..")
                    or ".." in name
                    or "/" in name
                    or "\\" in name
                    or "\x00" in name
                    or Path(name).is_absolute()
                    or (len(name) >= 2 and name[0].isalpha() and name[1] == ":")
                ):
                    raise XNBError(f"invalid sprite name {name!r}")
                if x < 0 or y < 0 or w <= 0 or h <= 0 or x + w > image.width or y + h > image.height:
                    raise XNBError(f"sprite {name!r} rect is outside the image")
                target = (out_dir / f"{name}.png").resolve()
                if not target.is_relative_to(out_dir.resolve()):
                    raise XNBError(f"sprite {name!r} escapes output directory")
                image.crop((x, y, x + w, y + h)).save(target, "PNG")
    except (OSError, XNBError, json.JSONDecodeError) as exc:
        print(f"xnb_tex_extract: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
