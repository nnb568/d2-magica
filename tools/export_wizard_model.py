#!/usr/bin/env python3
"""Export the Magicka wizard avatar (XNB skinned model + clips) to glTF/GLB.

Reads the XNA 3.1 SkinnedModel XNB pair (mesh + animation) plus the robe/detail
textures, and writes a self-contained ``wizard.glb`` (geometry, skin, embedded
base-colour texture and animation clips) next to a ``manifest.json``.

The XNB container uses LZX compression; a fast table-based decoder lives here and
reuses the DXT/colour surface decoders from ``tools/xnb_tex_extract.py``.
"""

from __future__ import annotations

import argparse
import json
import math
import os
import struct
import sys
from pathlib import Path

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))

from xnb_tex_extract import (  # noqa: E402
    Reader,
    XNBError,
    _decode_color,
    _decode_dxt,
    _position_tables,
)

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_MESH = ROOT / "assets_raw/Content/Models/Characters/Wizard/avatar_wizard1_mesh_0.xnb"
DEFAULT_ANIM = ROOT / "assets_raw/Content/Models/Characters/Wizard/wizard_animation_0.xnb"
DEFAULT_OUT = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "d2-magica" / "wizard_model"

WIZARD_DIR = DEFAULT_MESH.parent
ROBE_COLOR = (46, 92, 217)  # royal blue

CLIP_ORDER = [
    "idle",
    "move_walk",
    "move_run",
    "cast_force_push",
    "hit_slide",
    "die",
]

VERTEX_STRIDE = 68
BLEND_INDEX_OFFSET = 12
BLEND_WEIGHT_OFFSET = 16
NORMAL_OFFSET = 32
UV0_OFFSET = 44
UV1_OFFSET = 52


# ---------------------------------------------------------------------------
# LZX bit reader / decoder (table based)
# ---------------------------------------------------------------------------


class LZXBits:
    """MSB-first bit stream carried in little-endian 16-bit words."""

    __slots__ = ("data", "size", "pos", "buf", "nbits")

    def __init__(self, data: bytes):
        self.data = data
        self.size = len(data)
        self.pos = 0
        self.buf = 0
        self.nbits = 0

    def _fill(self, need: int) -> None:
        data, pos, buf, nbits = self.data, self.pos, self.buf, self.nbits
        size = self.size
        while nbits < need:
            if pos + 2 <= size:
                buf = (buf << 16) | (data[pos] | (data[pos + 1] << 8))
                pos += 2
                nbits += 16
            else:
                if pos < size:  # tolerate a stray trailing byte
                    buf = (buf << 8) | data[pos]
                    pos += 1
                    nbits += 8
                buf <<= need - nbits
                nbits = need
        self.buf, self.pos, self.nbits = buf, pos, nbits

    def bits(self, count: int) -> int:
        if count <= 0:
            return 0
        if self.nbits < count:
            self._fill(count)
        self.nbits -= count
        return (self.buf >> self.nbits) & ((1 << count) - 1)

    def peek(self, count: int) -> int:
        if self.nbits < count:
            self._fill(count)
        return (self.buf >> (self.nbits - count)) & ((1 << count) - 1)

    def drop(self, count: int) -> None:
        self.nbits -= count

    def align(self) -> None:
        self.nbits = 0

    def raw(self, count: int) -> bytes:
        self.align()
        start = self.pos
        if start + count > self.size:
            raise XNBError("truncated LZX uncompressed block")
        self.pos = start + count
        return self.data[start:start + count]


def _huffman_table(lengths: list[int]) -> tuple[list[tuple[int, int]], int]:
    """Build a flat prefix table: index by the next max_len bits (MSB first)."""
    max_len = max(lengths, default=0)
    if max_len > 16:
        raise XNBError("invalid LZX Huffman code length")
    if not max_len:
        raise XNBError("empty LZX Huffman tree")
    counts = [0] * (max_len + 1)
    for length in lengths:
        if length:
            counts[length] += 1
    code = 0
    next_code = [0] * (max_len + 1)
    for length in range(1, max_len + 1):
        code = (code + counts[length - 1]) << 1
        next_code[length] = code
    table: list[tuple[int, int]] = [(0, 0)] * (1 << max_len)
    for symbol, length in enumerate(lengths):
        if not length:
            continue
        start = next_code[length] << (max_len - length)
        next_code[length] += 1
        table[start:start + (1 << (max_len - length))] = [(symbol, length)] * (
            1 << (max_len - length))
    return table, max_len


class LZXDecoder:
    """LZX decoder for the 64 KiB window used by XNB (identical to CAB's -lzx:16)."""

    WINDOW_BITS = 16

    def __init__(self):
        self.window = bytearray(1 << self.WINDOW_BITS)
        self.window_mask = len(self.window) - 1
        self.window_pos = 0
        self.r0 = self.r1 = self.r2 = 1
        self.extra_bits, self.position_base = _position_tables(self.WINDOW_BITS)
        self.main_symbols = 256 + len(self.extra_bits) * 8
        self.length_symbols = 249
        # Extra slots absorb code-length runs that overshoot the tree (as liblzx).
        self.main_lengths = [0] * (self.main_symbols + 64)
        self.length_lengths = [0] * (self.length_symbols + 64)
        self.block_type = 0
        self.block_length = 0
        self.block_remaining = 0
        self.header_read = False
        self.main_table: list[tuple[int, int]] = []
        self.main_max = 0
        self.length_table: list[tuple[int, int]] = []
        self.length_max = 0
        self.aligned_table: list[tuple[int, int]] = []
        self.aligned_max = 0

    @staticmethod
    def _read_lengths(bits: LZXBits, lengths: list[int], first: int, last: int) -> None:
        pretree, pretree_max = _huffman_table([bits.bits(4) for _ in range(20)])
        index = first
        while index < last:
            symbol, _ = pretree[bits.peek(pretree_max)]
            bits.drop(pretree[bits.peek(pretree_max)][1])
            if symbol == 17:
                run = bits.bits(4) + 4
                new_length = 0
            elif symbol == 18:
                run = bits.bits(5) + 20
                new_length = 0
            elif symbol == 19:
                run = bits.bits(1) + 4
                delta, _ = pretree[bits.peek(pretree_max)]
                bits.drop(pretree[bits.peek(pretree_max)][1])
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
        self.block_length = self.block_remaining = (bits.bits(16) << 8) | bits.bits(8)
        if not self.block_remaining:
            raise XNBError("empty LZX block")
        if self.block_type == 2:
            self.aligned_table, self.aligned_max = _huffman_table(
                [bits.bits(3) for _ in range(8)])
        elif self.block_type not in (1, 3):
            raise XNBError(f"unsupported LZX block type {self.block_type}")
        if self.block_type in (1, 2):
            self._read_lengths(bits, self.main_lengths, 0, 256)
            self._read_lengths(bits, self.main_lengths, 256, self.main_symbols)
            self.main_table, self.main_max = _huffman_table(
                self.main_lengths[:self.main_symbols])
            self._read_lengths(bits, self.length_lengths, 0, self.length_symbols)
            self.length_table, self.length_max = _huffman_table(
                self.length_lengths[:self.length_symbols])
        else:
            bits.align()
            self.r0, self.r1, self.r2 = struct.unpack("<III", bits.raw(12))

    def _decode_run(self, bits: LZXBits, this_run: int) -> None:
        window = self.window
        mask = self.window_mask
        pos = self.window_pos
        main_table, main_max = self.main_table, self.main_max
        length_table, length_max = self.length_table, self.length_max
        aligned_table, aligned_max = self.aligned_table, self.aligned_max
        extra = self.extra_bits
        base = self.position_base
        block_type = self.block_type
        peek, drop = bits.peek, bits.drop
        window_len = len(window)
        consumed = 0
        while consumed < this_run:
            code = peek(main_max)
            symbol, length = main_table[code]
            drop(length)
            if symbol < 256:
                window[pos] = symbol
                pos = (pos + 1) & mask
                consumed += 1
                continue

            match = symbol - 256
            length = match & 7
            slot = match >> 3
            if length == 7:
                code = peek(length_max)
                sub, sub_len = length_table[code]
                drop(sub_len)
                length += sub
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
                eb = extra[slot]
                offset = base[slot] - 2
                if block_type == 2 and eb >= 3:
                    hi = bits.bits(eb - 3) << 3 if eb > 3 else 0
                    code = peek(aligned_max)
                    sub, sub_len = aligned_table[code]
                    drop(sub_len)
                    offset += hi + sub
                elif eb:
                    offset += bits.bits(eb)
                else:
                    offset = 1
                self.r2, self.r1, self.r0 = self.r1, self.r0, offset
            if offset <= 0 or offset > window_len:
                raise XNBError(f"invalid LZX match offset {offset}")
            src = pos - offset
            for _ in range(length):
                window[pos] = window[src & mask]
                pos = (pos + 1) & mask
                src += 1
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
                bits.bits(32)

        togo = output_size
        while togo > 0:
            if not self.block_remaining:
                self._block_header(bits)
            amount = min(self.block_remaining, togo)
            self.block_remaining -= amount
            togo -= amount
            if self.block_type == 3:
                window, mask = self.window, self.window_mask
                pos = self.window_pos
                for byte in bits.raw(amount):
                    window[pos] = byte
                    pos = (pos + 1) & mask
                self.window_pos = pos
                if not self.block_remaining and self.block_length & 1:
                    bits.raw(1)  # uncompressed blocks are padded to a word boundary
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
        if first == 0xFF:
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


# ---------------------------------------------------------------------------
# XNB object model
# ---------------------------------------------------------------------------


class Bone:
    __slots__ = ("index", "name", "translation", "rotation", "scale",
                 "inverse_bind", "parent", "children")

    def __init__(self):
        self.index = 0
        self.name = ""
        self.translation = (0.0, 0.0, 0.0)
        self.rotation = (0.0, 0.0, 0.0, 1.0)
        self.scale = (1.0, 1.0, 1.0)
        self.inverse_bind: list[float] = []
        self.parent = -1
        self.children: list[int] = []


class Clip:
    __slots__ = ("name", "duration", "channels")

    def __init__(self):
        self.name = ""
        self.duration = 0.0
        self.channels: list[tuple[str, list[tuple[float, tuple, tuple, tuple]]]] = []


class ModelPart:
    __slots__ = ("name", "vertices", "indices")

    def __init__(self):
        self.name = ""
        self.vertices: list[bytes] = []
        self.indices: list[int] = []


class Model:
    def __init__(self):
        self.bones: list[Bone] = []
        self.bind_poses: list[list[float]] = []
        self.parts: list[ModelPart] = []
        self.effects: list = []
        self.root_bone = 0
        self.bone_parents: list[int] = []


def _f32(r: Reader) -> float:
    return struct.unpack("<f", r.take(4))[0]


def _f32s(r: Reader, count: int) -> list[float]:
    return list(struct.unpack(f"<{count}f", r.take(4 * count)))


def _bool(r: Reader) -> bool:
    return bool(r.u8())


class ContentParser:
    """Reads a decompressed XNB payload into plain Python objects."""

    def __init__(self, payload: bytes, version: int):
        self.r = Reader(payload)
        self.version = version
        count = self.r.varint()
        if count > 4096:
            raise XNBError("unreasonable XNB type-reader count")
        self.readers = [(self.r.string(), self.r.i32()) for _ in range(count)]
        self.names = [self._short(name) for name, _ in self.readers]
        self.handlers = {
            "SkinnedModel": self._skinned_model,
            "Model": self._model,
            "SkinnedModelBone": self._bone,
            "AnimationClip": self._clip,
            "SkinnedModelBasicEffect": self._basic_effect,
            "BasicEffect": self._basic_effect,
            "VertexDeclaration": self._vertex_declaration,
            "VertexBuffer": self._vertex_buffer,
            "IndexBuffer": self._index_buffer,
            "Texture2D": self._texture2d,
            "ExternalReference": lambda: self._external(),
            "String": lambda: self.r.string(),
        }
        self.shared_count = self.r.varint()
        self.root = self.read_obj()
        self.shared = [self.read_obj() for _ in range(self.shared_count)]

    @staticmethod
    def _short(type_name: str) -> str:
        name = type_name.split(",", 1)[0].strip()
        name = name.rsplit(".", 1)[-1]
        if name.endswith("Reader"):
            name = name[:-len("Reader")]
        return name

    def read_obj(self):
        tid = self.r.varint()
        if tid == 0:
            return None
        if not 0 < tid <= len(self.readers):
            raise XNBError(f"invalid type-reader index {tid}")
        name = self.names[tid - 1]
        handler = self.handlers.get(name)
        if handler is None:
            raise XNBError(f"unsupported type reader {self.readers[tid - 1][0]!r}")
        return handler()

    def _skinned_model(self) -> dict:
        model = self.read_obj()
        shared_bones = [self.r.varint() for _ in range(self.r.i32())]
        clip_indices = [self.r.varint() for _ in range(self.r.i32())]
        return {"model": model, "shared_bones": shared_bones, "clips": clip_indices}

    def _model(self) -> Model:
        model = Model()
        count = self.r.u32()
        for _ in range(count):
            model.bones.append(self.read_obj())
            model.bind_poses.append(_f32s(self.r, 16))
        bone_ref = self.r.u8 if count < 255 else self.r.u32
        for _ in range(count):
            model.bone_parents.append(bone_ref())
            for _ in range(self.r.u32()):
                bone_ref()
        for _ in range(self.r.u32()):
            self.read_obj()  # vertex declarations
        for _ in range(self.r.u32()):
            part = ModelPart()
            part.name = self.read_obj()
            bone_ref()  # parent bone
            _f32s(self.r, 4)  # bounding sphere
            buffer = self.read_obj()
            index_buffer = self.read_obj()
            self.read_obj()  # tag
            for _ in range(self.r.u32()):
                _f32s(self.r, 6)  # bounds
                self.read_obj()
                model.effects.append(self.r.varint())
            part.vertices = buffer
            part.indices = index_buffer
            model.parts.append(part)
        model.root_bone = bone_ref()
        self.read_obj()  # model tag
        return model

    def _bone(self) -> Bone:
        bone = Bone()
        bone.index = struct.unpack("<H", self.r.take(2))[0]
        bone.name = self.r.string()
        bone.translation = tuple(_f32s(self.r, 3))
        bone.rotation = tuple(_f32s(self.r, 4))
        bone.scale = tuple(_f32s(self.r, 3))
        bone.inverse_bind = _f32s(self.r, 16)
        bone.parent = self.r.varint()
        bone.children = [self.r.varint() for _ in range(self.r.i32())]
        return bone

    def _clip(self) -> Clip:
        clip = Clip()
        clip.name = self.r.string()
        clip.duration = _f32(self.r)
        for _ in range(self.r.i32()):
            bone_name = self.r.string()
            keys = []
            for _ in range(self.r.i32()):
                time = _f32(self.r)
                translation = tuple(_f32s(self.r, 3))
                rotation = tuple(_f32s(self.r, 4))
                scale = tuple(_f32s(self.r, 3))
                keys.append((time, translation, rotation, scale))
            clip.channels.append((bone_name, keys))
        return clip

    def _basic_effect(self):
        self.r.u8()
        _f32(self.r)
        _f32s(self.r, 3)
        _f32s(self.r, 3)
        for _ in range(7):
            _bool(self.r)
        return [self.read_obj() for _ in range(6)]

    def _vertex_declaration(self) -> list[tuple[int, int, int, int, int, int]]:
        return [struct.unpack("<HHBBBB", self.r.take(8)) for _ in range(self.r.i32())]

    def _vertex_buffer(self) -> list[bytes]:
        size = self.r.u32()
        raw = self.r.take(size)
        if size % VERTEX_STRIDE:
            raise XNBError(f"vertex buffer size {size} is not a multiple of {VERTEX_STRIDE}")
        return [raw[o:o + VERTEX_STRIDE] for o in range(0, size, VERTEX_STRIDE)]

    def _index_buffer(self) -> list[int]:
        is16 = self.r.u8()
        size = self.r.u32()
        raw = self.r.take(size)
        if is16:
            return list(struct.unpack(f"<{size // 2}H", raw[:size - size % 2]))
        return list(raw)

    def _texture2d(self) -> Image.Image:
        fmt, width, height, mips = self.r.i32(), self.r.i32(), self.r.i32(), self.r.i32()
        if width <= 0 or height <= 0 or mips <= 0:
            raise XNBError("invalid Texture2D dimensions")
        size = self.r.i32()
        if size < 0:
            raise XNBError("negative Texture2D mip size")
        data = self.r.take(size)
        if self.version == 4:
            fmt = {1: 0, 28: 4, 30: 5, 32: 6}.get(fmt, fmt)
        if fmt == 0:
            return _decode_color(data, width, height, self.version == 5)
        if fmt in (4, 5, 6):
            return _decode_dxt(data, width, height, fmt)
        raise XNBError(f"unsupported Texture2D surface format {fmt}")

    def _external(self) -> str:
        return self.r.string()


def load_content(path: Path) -> ContentParser:
    data = path.read_bytes()
    if len(data) < 10 or data[:3] != b"XNB":
        raise XNBError(f"{path} is not an XNB file")
    version, flags = data[4], data[5]
    if version not in (4, 5):
        raise XNBError(f"unsupported XNB version {version}")
    file_size = struct.unpack_from("<I", data, 6)[0]
    if file_size > len(data):
        raise XNBError(f"{path} declares a larger file than provided")
    payload = data[10:file_size]
    if flags & 0x80:
        payload = decompress_xnb_lzx(payload)
    return ContentParser(payload, version)


def load_texture(path: Path) -> Image.Image:
    return load_content(path).root


# ---------------------------------------------------------------------------
# Textures
# ---------------------------------------------------------------------------


def _soft_light(base: float, blend: float) -> float:
    if blend <= 0.5:
        return base - (1.0 - 2.0 * blend) * base * (1.0 - base)
    d = ((16.0 * base - 12.0) * base + 4.0) * base if base <= 0.25 else math.sqrt(base)
    return base + (2.0 * blend - 1.0) * (d - base)


def combine_robe(base: Image.Image, details: Image.Image) -> Image.Image:
    """Royal-blue robe (soft-light blended with multiply) with details on top."""
    base = base.convert("RGBA")
    if details.size != base.size:
        details = details.resize(base.size, Image.LANCZOS)
    else:
        details = details.convert("RGBA")

    tint = [c / 255.0 for c in ROBE_COLOR]
    base_px = base.load()
    detail_px = details.load()
    out = Image.new("RGBA", base.size)
    out_px = out.load()
    width, height = base.size
    for y in range(height):
        for x in range(width):
            br, bg, bb, ba = base_px[x, y]
            channels = []
            for index, value in enumerate((br, bg, bb)):
                cb = value / 255.0
                blend = tint[index]
                soft = _soft_light(cb, blend)
                mult = cb * blend
                channels.append(int(round(255.0 * (0.5 * soft + 0.5 * mult))))
            dr, dg, db, da = detail_px[x, y]
            alpha = da / 255.0
            red = int(round(dr * alpha + channels[0] * (1.0 - alpha)))
            green = int(round(dg * alpha + channels[1] * (1.0 - alpha)))
            blue = int(round(db * alpha + channels[2] * (1.0 - alpha)))
            out_px[x, y] = (red, green, blue, max(ba, da))
    return out


# ---------------------------------------------------------------------------
# glTF/GLB building
# ---------------------------------------------------------------------------


def _normalize(vector) -> tuple[float, float, float]:
    length = math.sqrt(sum(v * v for v in vector))
    if length < 1e-12:
        return (0.0, 0.0, 1.0)
    return tuple(v / length for v in vector)


def _normalize_quat(quat) -> tuple[float, float, float, float]:
    length = math.sqrt(sum(v * v for v in quat))
    if length < 1e-12:
        return (0.0, 0.0, 0.0, 1.0)
    return tuple(v / length for v in quat)


def _quat_sign_fix(quat, previous):
    """Keep consecutive quaternions in the same hemisphere for clean slerp."""
    dot = sum(a * b for a, b in zip(quat, previous))
    if dot < 0.0:
        return tuple(-v for v in quat)
    return quat


class GlbBuilder:
    FLOAT = 5126
    UBYTE = 5121
    USHORT = 5123
    ARRAY_BUFFER = 34962
    ELEMENT_ARRAY_BUFFER = 34963

    def __init__(self):
        self.bin = bytearray()
        self.views: list[dict] = []
        self.accessors: list[dict] = []
        self.doc = {
            "asset": {"version": "2.0", "generator": "export_wizard_model.py"},
            "scene": 0,
            "scenes": [{"nodes": []}],
            "nodes": [],
            "meshes": [],
            "materials": [],
            "buffers": [{"byteLength": 0}],
            "bufferViews": self.views,
            "accessors": self.accessors,
        }

    def add_view(self, data: bytes, target: int | None = None) -> int:
        while len(self.bin) % 4:
            self.bin.append(0)
        offset = len(self.bin)
        self.bin += data
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        self.views.append(view)
        return len(self.views) - 1

    def add_accessor(self, view: int, component: int, count: int, kind: str,
                     minimum=None, maximum=None) -> int:
        accessor = {"bufferView": view, "componentType": component,
                    "count": count, "type": kind}
        if minimum is not None:
            accessor["min"] = minimum
        if maximum is not None:
            accessor["max"] = maximum
        self.accessors.append(accessor)
        return len(self.accessors) - 1

    def to_glb(self) -> bytes:
        self.doc["buffers"][0]["byteLength"] = len(self.bin)
        json_bytes = json.dumps(self.doc, separators=(",", ":")).encode("utf-8")
        json_bytes += b" " * ((4 - len(json_bytes) % 4) % 4)
        binary = bytes(self.bin) + b"\0" * ((4 - len(self.bin) % 4) % 4)
        total = 12 + 8 + len(json_bytes) + 8 + len(binary)
        out = bytearray()
        out += struct.pack("<III", 0x46546C67, 2, total)
        out += struct.pack("<II", len(json_bytes), 0x4E4F534A) + json_bytes
        out += struct.pack("<II", len(binary), 0x004E4942) + binary
        return bytes(out)


def _collect_geometry(model: Model):
    positions: list[tuple[float, float, float]] = []
    normals: list[tuple[float, float, float]] = []
    uvs0: list[tuple[float, float]] = []
    uvs1: list[tuple[float, float]] = []
    joints: list[tuple[int, int, int, int]] = []
    weights: list[tuple[float, float, float, float]] = []
    indices: list[int] = []
    flips = 0
    tris = 0

    for part in model.parts:
        base = len(positions)
        for vertex in part.vertices:
            position = struct.unpack_from("<3f", vertex, 0)
            blend_indices = struct.unpack_from("<4B", vertex, BLEND_INDEX_OFFSET)
            blend_weights = struct.unpack_from("<4f", vertex, BLEND_WEIGHT_OFFSET)
            normal = struct.unpack_from("<3f", vertex, NORMAL_OFFSET)
            uv0 = struct.unpack_from("<2f", vertex, UV0_OFFSET)
            uv1 = struct.unpack_from("<2f", vertex, UV1_OFFSET)
            total = sum(blend_weights)
            if total <= 1e-6:
                blend_weights = (1.0, 0.0, 0.0, 0.0)
                blend_indices = (0, 0, 0, 0)
            else:
                blend_weights = tuple(w / total for w in blend_weights)
            positions.append(position)
            normals.append(_normalize(normal))
            uvs0.append(uv0)
            uvs1.append(uv1)
            joints.append(tuple(blend_indices))
            weights.append(blend_weights)

        local = [index + base for index in part.indices]
        for i in range(0, len(local) - 2, 3):
            a, b, c = local[i], local[i + 1], local[i + 2]
            pa, pb, pc = positions[a], positions[b], positions[c]
            edge1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
            edge2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
            face = (edge1[1] * edge2[2] - edge1[2] * edge2[1],
                    edge1[2] * edge2[0] - edge1[0] * edge2[2],
                    edge1[0] * edge2[1] - edge1[1] * edge2[0])
            reference = tuple(normals[a][k] + normals[b][k] + normals[c][k] for k in range(3))
            if face[0] * reference[0] + face[1] * reference[1] + face[2] * reference[2] < 0.0:
                b, c = c, b
                flips += 1
            indices.extend((a, b, c))
            tris += 1

    return positions, normals, uvs0, uvs1, joints, weights, indices, tris, flips


def _accessor_min_max(values):
    if not values:
        return [0.0], [0.0]
    width = len(values[0])
    return ([min(v[i] for v in values) for i in range(width)],
            [max(v[i] for v in values) for i in range(width)])


def build_glb(model: Model, clips: list[Clip], texture_name: str, texture_png: bytes,
              scale: float = 1.0):
    positions, normals, uvs0, uvs1, joints, weights, indices, tris, flips = (
        _collect_geometry(model))
    if scale != 1.0:
        positions = [tuple(v * scale for v in p) for p in positions]

    glb = GlbBuilder()
    accessors = glb.accessors
    views = glb.views

    pos_min, pos_max = _accessor_min_max(positions)
    view = glb.add_view(struct.pack(f"<{len(positions) * 3}f",
                                    *[c for p in positions for c in p]),
                        GlbBuilder.ARRAY_BUFFER)
    position_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(positions), "VEC3",
                                         pos_min, pos_max)

    view = glb.add_view(struct.pack(f"<{len(normals) * 3}f",
                                    *[c for n in normals for c in n]),
                        GlbBuilder.ARRAY_BUFFER)
    normal_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(normals), "VEC3")

    view = glb.add_view(struct.pack(f"<{len(uvs0) * 2}f", *[c for t in uvs0 for c in t]),
                        GlbBuilder.ARRAY_BUFFER)
    uv0_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(uvs0), "VEC2")

    view = glb.add_view(struct.pack(f"<{len(uvs1) * 2}f", *[c for t in uvs1 for c in t]),
                        GlbBuilder.ARRAY_BUFFER)
    uv1_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(uvs1), "VEC2")

    view = glb.add_view(struct.pack(f"<{len(joints) * 4}B", *[c for j in joints for c in j]),
                        GlbBuilder.ARRAY_BUFFER)
    joints_accessor = glb.add_accessor(view, GlbBuilder.UBYTE, len(joints), "VEC4")

    view = glb.add_view(struct.pack(f"<{len(weights) * 4}f",
                                    *[c for w in weights for c in w]),
                        GlbBuilder.ARRAY_BUFFER)
    weights_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(weights), "VEC4")

    view = glb.add_view(struct.pack(f"<{len(indices)}H", *indices),
                        GlbBuilder.ELEMENT_ARRAY_BUFFER)
    index_accessor = glb.add_accessor(view, GlbBuilder.USHORT, len(indices), "SCALAR")

    # Inverse bind matrices: raw row-major XNA matrices are already the
    # column-major M_xna^T glTF expects.
    inverse_bind: list[float] = []
    for bone in model.bones:
        inverse_bind.extend(bone.inverse_bind)
    if len(inverse_bind) != len(model.bones) * 16:
        raise XNBError("bone inverse bind matrix count mismatch")
    view = glb.add_view(struct.pack(f"<{len(inverse_bind)}f", *inverse_bind))
    ibm_accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(model.bones), "MAT4")

    image_view = glb.add_view(texture_png)
    glb.doc["images"] = [{"bufferView": image_view, "mimeType": "image/png"}]
    glb.doc["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497,
                            "wrapT": 10497}]
    glb.doc["textures"] = [{"sampler": 0, "source": 0}]
    glb.doc["materials"] = [{
        "name": "wizard_robe",
        "doubleSided": True,
        "pbrMetallicRoughness": {
            "baseColorTexture": {"index": 0},
            "metallicFactor": 0.0,
            "roughnessFactor": 0.75,
        },
    }]

    glb.doc["meshes"] = [{
        "name": "wizard",
        "primitives": [{
            "attributes": {
                "POSITION": position_accessor,
                "NORMAL": normal_accessor,
                "TEXCOORD_0": uv0_accessor,
                "TEXCOORD_1": uv1_accessor,
                "JOINTS_0": joints_accessor,
                "WEIGHTS_0": weights_accessor,
            },
            "indices": index_accessor,
            "material": 0,
            "mode": 4,
        }],
    }]

    nodes = glb.doc["nodes"]
    bone_nodes: list[int] = []
    for bone in model.bones:
        node = {
            "name": bone.name or f"bone_{bone.index}",
            "translation": list(bone.translation),
            "rotation": list(_normalize_quat(bone.rotation)),
            "scale": list(bone.scale),
        }
        nodes.append(node)
        bone_nodes.append(len(nodes) - 1)

    roots: list[int] = []
    for bone in model.bones:
        if 0 <= bone.parent < len(bone_nodes):
            parent = nodes[bone_nodes[bone.parent]]
            parent.setdefault("children", []).append(bone_nodes[bone.index])
        else:
            roots.append(bone_nodes[bone.index])

    mesh_node = len(nodes)
    nodes.append({"name": "wizard_mesh", "mesh": 0, "skin": 0})
    roots.append(mesh_node)
    glb.doc["scenes"][0]["nodes"] = roots

    glb.doc["skins"] = [{
        "name": "wizard_skin",
        "joints": bone_nodes,
        "inverseBindMatrices": ibm_accessor,
        "skeleton": bone_nodes[0],
    }]

    bone_lookup = {}
    for bone in model.bones:
        bone_lookup.setdefault(bone.name, bone_nodes[bone.index])
        bone_lookup.setdefault(bone.name.lower(), bone_nodes[bone.index])

    animations = []
    for clip in clips:
        samplers: list[dict] = []
        channels: list[dict] = []
        for bone_name, keys in clip.channels:
            node = bone_lookup.get(bone_name)
            if node is None:
                node = bone_lookup.get(bone_name.lower())
            if node is None or not keys:
                continue
            times = [key[0] for key in keys]
            time_view = glb.add_view(struct.pack(f"<{len(times)}f", *times))
            time_accessor = glb.add_accessor(time_view, GlbBuilder.FLOAT, len(times),
                                             "SCALAR", [min(times)], [max(times)])
            translations = []
            rotations = []
            scales = []
            previous = None
            for _, translation, rotation, key_scale in keys:
                quat = _normalize_quat(rotation)
                if previous is not None:
                    quat = _quat_sign_fix(quat, previous)
                previous = quat
                translations.append(translation)
                rotations.append(quat)
                scales.append(key_scale)
            for values, kind, path in (
                (translations, "VEC3", "translation"),
                (rotations, "VEC4", "rotation"),
                (scales, "VEC3", "scale"),
            ):
                flat = [c for value in values for c in value]
                view = glb.add_view(struct.pack(f"<{len(flat)}f", *flat))
                accessor = glb.add_accessor(view, GlbBuilder.FLOAT, len(values), kind)
                samplers.append({"input": time_accessor, "output": accessor,
                                 "interpolation": "LINEAR"})
                channels.append({"sampler": len(samplers) - 1,
                                 "target": {"node": node, "path": path}})
        if channels:
            animations.append({"name": clip.name, "samplers": samplers,
                               "channels": channels})
    glb.doc["animations"] = animations

    return glb, {
        "vertices": len(positions),
        "triangles": tris,
        "indices": len(indices),
        "winding_flips": flips,
        "accessors": accessors,
        "texture": texture_name,
    }


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def _pick_clips(shared, indices: list[int]) -> list[Clip]:
    available = [item for item in shared if isinstance(item, Clip)]
    if not indices or len(indices) >= len(available):
        clips = available
    else:
        clips = [available[i - 1] for i in indices if 0 < i <= len(available)]
    ordered: list[Clip] = []
    used = set()
    for wanted in CLIP_ORDER:
        for clip in clips:
            if id(clip) in used:
                continue
            lowered = clip.name.lower()
            if wanted in lowered or lowered in wanted:
                ordered.append(clip)
                used.add(id(clip))
                break
    for clip in clips:
        if id(clip) not in used:
            ordered.append(clip)
            used.add(id(clip))
    for clip in ordered:
        clip.name = clip.name.strip() or "clip"
    return ordered


def _rename_clips(clips: list[Clip]) -> list[Clip]:
    if len(clips) <= len(CLIP_ORDER) and len(clips) > 1:
        for clip, wanted in zip(clips, CLIP_ORDER):
            clip.name = wanted
        return clips
    return clips


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mesh", type=Path, default=DEFAULT_MESH)
    parser.add_argument("--anim", type=Path, default=DEFAULT_ANIM)
    parser.add_argument("--out-dir", type=Path, default=DEFAULT_OUT)
    args = parser.parse_args(argv)

    try:
        out_dir = args.out_dir
        if out_dir == DEFAULT_OUT:
            missing = []
            current = out_dir
            while not current.exists():
                missing.append(current)
                if current.parent == current:
                    break
                current = current.parent
            for directory in reversed(missing):
                directory.mkdir(mode=0o700, exist_ok=True)
        else:
            out_dir.mkdir(parents=True, exist_ok=True)

        mesh_parser = load_content(args.mesh)
        mesh_root = mesh_parser.root
        if not isinstance(mesh_root, dict) or not isinstance(mesh_root.get("model"), Model):
            raise XNBError("mesh file does not contain a skinned model")
        mesh_model = mesh_root["model"]
        shared_to_bone: dict[int, Bone] = {}
        sbones: list[Bone] = []
        for ref in mesh_root["shared_bones"]:
            if 1 <= ref <= len(mesh_parser.shared) and isinstance(mesh_parser.shared[ref - 1], Bone):
                b = mesh_parser.shared[ref - 1]
                shared_to_bone[ref] = b
                sbones.append(b)
        sbones.sort(key=lambda b: b.index)
        for b in sbones:
            pb = shared_to_bone.get(b.parent)
            b.parent = pb.index if pb is not None else -1
        mesh_model.bones = sbones

        anim_parser = load_content(args.anim)
        anim_root = anim_parser.root
        if isinstance(anim_root, dict):
            clips = _pick_clips(anim_parser.shared, anim_root.get("clips", []))
        else:
            clips = _pick_clips(anim_parser.shared, [])
        clips = _rename_clips(clips)
        if not clips:
            raise XNBError("no animation clips found")

        texture_dir = args.mesh.parent
        base = load_texture(texture_dir / "avatar_base_0.xnb")
        details = load_texture(texture_dir / "avatar_details_0.xnb")
        base_path = out_dir / "avatar_base_0.png"
        details_path = out_dir / "avatar_details_0.png"
        combined_path = out_dir / "avatar_combined.png"
        base.save(base_path, "PNG")
        details.save(details_path, "PNG")
        combined = combine_robe(base, details)
        combined.save(combined_path, "PNG")

        glb, stats = build_glb(mesh_model, clips, combined_path.name,
                               combined_path.read_bytes())
        glb_path = out_dir / "wizard.glb"
        glb_path.write_bytes(glb.to_glb())

        manifest = {
            "source": {
                "mesh": str(args.mesh),
                "animation": str(args.anim),
            },
            "files": {
                "model": glb_path.name,
                "textures": [base_path.name, details_path.name, combined_path.name],
            },
            "counts": {
                "vertices": stats["vertices"],
                "triangles": stats["triangles"],
                "indices": stats["indices"],
                "bones": len(mesh_model.bones),
                "clips": len(clips),
                "materials": 1,
                "textures": 3,
            },
            "winding_flips": stats["winding_flips"],
            "bones": [bone.name for bone in mesh_model.bones],
            "clips": [
                {
                    "name": clip.name,
                    "duration": round(clip.duration, 6),
                    "bones": len(clip.channels),
                }
                for clip in clips
            ],
            "textures": {
                "base": base_path.name,
                "details": details_path.name,
                "combined": combined_path.name,
            },
        }
        (out_dir / "manifest.json").write_text(
            json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        print(f"wizard.glb: {stats['vertices']} verts, {stats['triangles']} tris, "
              f"{len(mesh_model.bones)} bones, {len(clips)} clips -> {out_dir}")
    except (OSError, XNBError, ValueError) as exc:
        print(f"export_wizard_model: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
