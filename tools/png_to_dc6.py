#!/usr/bin/env python3
"""Pack PNG sprites into Diablo II .dc6 files.

Sprites are quantized against a 768-byte Diablo II palette (256 BGR triples,
so RGB = (byte2, byte1, byte0)). Fully or partially transparent pixels
(alpha < 128) become palette index 0; every other pixel is mapped to the
nearest Euclidean RGB match among indices 1..255, so index 0 is never used
for an opaque pixel.

The written file is a single-direction DC6:

    24-byte header  <6I: version, flags, encoding, termination,
                         directions, frames_per_dir
    N * uint32      absolute little-endian file offsets of the frames
    N * frame       <3I2i3I header, RLE stream, 3 * 0xEE terminator

RLE rows are stored bottom-to-top. Transparent runs use 0x80 | count, opaque
runs use count followed by raw palette bytes (count 1..127), and 0x80 ends a
row. Trailing transparent pixels are omitted before the row terminator.

Usage:
    python3 tools/png_to_dc6.py --output out.dc6 frame0.png frame1.png
    python3 tools/png_to_dc6.py --generate-test-icons \
        --test-icons-dir /tmp/magicka_test_icons --output out.dc6
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:  # pragma: no cover
    sys.exit("Pillow is required: pip install Pillow")

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PALETTE = ROOT / "assets_d2" / "palettes" / "units_pal.dat"
DEFAULT_TEST_ICONS = (
    Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache"))
    / "d2-magica"
    / "test_icons"
)

PALETTE_SIZE = 768
HEADER = struct.Struct("<6I")
FRAME_HEADER = struct.Struct("<3I2i3I")
END_OF_LINE = 0x80
MAX_RUN = 127
FRAME_TERMINATOR = b"\xEE\xEE\xEE"
ALPHA_CUTOFF = 128


class Palette:
    """Diablo II palette with nearest-colour lookup."""

    def __init__(self, path: Path) -> None:
        raw = Path(path).read_bytes()
        if len(raw) != PALETTE_SIZE:
            raise ValueError(
                f"{path}: expected {PALETTE_SIZE} bytes, got {len(raw)}"
            )
        self.colors = [
            (raw[i * 3 + 2], raw[i * 3 + 1], raw[i * 3]) for i in range(256)
        ]
        self._cache: dict[tuple[int, int, int], int] = {}

    def color(self, index: int) -> tuple[int, int, int]:
        return self.colors[index]

    def nearest_index(self, rgb: tuple[int, int, int]) -> int:
        """Nearest Euclidean match among cross-act indices 1..224 and 255 (never 0 or act-dependent 225..254)."""
        cached = self._cache.get(rgb)
        if cached is not None:
            return cached
        r, g, b = rgb
        best_index = 1
        best_distance = None
        for index in (*range(1, 225), 255):
            pr, pg, pb = self.colors[index]
            distance = (r - pr) ** 2 + (g - pg) ** 2 + (b - pb) ** 2
            if best_distance is None or distance < best_distance:
                best_distance = distance
                best_index = index
                if distance == 0:
                    break
        self._cache[rgb] = best_index
        return best_index


def encode_row(row: list[int]) -> bytes:
    """Encode one pixel row (palette indices) as DC6 RLE bytes."""
    end = len(row)
    while end > 0 and row[end - 1] == 0:
        end -= 1

    out = bytearray()
    x = 0
    while x < end:
        transparent = row[x] == 0
        run = 1
        while x + run < end and run < MAX_RUN and (row[x + run] == 0) == transparent:
            run += 1
        if transparent:
            out.append(END_OF_LINE | run)
        else:
            out.append(run)
            out.extend(row[x : x + run])
        x += run
    out.append(END_OF_LINE)
    return bytes(out)


def encode_frame(image: Image.Image, palette: Palette) -> tuple[int, int, bytes]:
    """Quantize an image and return (width, height, rle bytes)."""
    rgba = image.convert("RGBA")
    width, height = rgba.size
    pixels = rgba.load()
    stream = bytearray()
    for y in range(height - 1, -1, -1):
        row = [
            0
            if pixels[x, y][3] < ALPHA_CUTOFF
            else palette.nearest_index(pixels[x, y][:3])
            for x in range(width)
        ]
        stream.extend(encode_row(row))
    return width, height, bytes(stream)


def build_dc6(images: list[Image.Image], palette: Palette) -> bytes:
    """Serialize frames as a single-direction DC6."""
    if not images:
        raise ValueError("no frames to pack")

    table_size = 4 * len(images)
    cursor = HEADER.size + table_size
    pointers: list[int] = []
    blobs: list[bytes] = []
    for image in images:
        width, height, stream = encode_frame(image, palette)
        length = len(stream)
        next_block = cursor + FRAME_HEADER.size + length + 3
        pointers.append(cursor)
        blobs.append(
            FRAME_HEADER.pack(0, width, height, 0, 0, 0, next_block, length)
            + stream
            + FRAME_TERMINATOR
        )
        cursor += FRAME_HEADER.size + length + 3

    header = HEADER.pack(6, 1, 0, 0xEEEEEEEE, 1, len(images))
    table = b"".join(struct.pack("<I", pointer) for pointer in pointers)
    return header + table + b"".join(blobs)


ICON_SIZE = 24
ICON_BG = (0, 0, 0, 0)


def _draw_water(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(12, 4), (17, 11), (18, 15), (15, 19), (9, 19), (6, 15), (7, 11)],
        fill=(60, 120, 255, 255),
    )


def _draw_life(draw: "ImageDraw.ImageDraw") -> None:
    draw.rectangle((10, 5, 14, 19), fill=(60, 200, 80, 255))
    draw.rectangle((5, 10, 19, 14), fill=(60, 200, 80, 255))


def _draw_shield(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(12, 4), (19, 7), (18, 14), (12, 20), (6, 14), (5, 7)],
        fill=(230, 190, 60, 255),
    )


def _draw_cold(draw: "ImageDraw.ImageDraw") -> None:
    colour = (100, 230, 255, 255)
    draw.line((12, 5, 12, 19), fill=colour, width=2)
    draw.line((5, 12, 19, 12), fill=colour, width=2)
    draw.line((7, 7, 17, 17), fill=colour, width=2)
    draw.line((7, 17, 17, 7), fill=colour, width=2)


def _draw_lightning(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(13, 4), (7, 13), (11, 13), (9, 20), (17, 10), (13, 10)],
        fill=(170, 90, 255, 255),
    )


def _draw_arcane(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [
            (12, 4),
            (14, 10),
            (20, 10),
            (15, 14),
            (17, 20),
            (12, 16),
            (7, 20),
            (9, 14),
            (4, 10),
            (10, 10),
        ],
        fill=(220, 40, 80, 255),
    )


def _draw_earth(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(5, 17), (8, 9), (13, 7), (18, 10), (20, 17)],
        fill=(140, 95, 55, 255),
    )
    draw.polygon([(9, 17), (11, 12), (15, 12), (17, 17)], fill=(110, 75, 45, 255))


def _draw_fire(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(12, 3), (16, 9), (15, 13), (18, 16), (16, 20), (8, 20), (6, 16), (9, 12), (8, 9)],
        fill=(255, 90, 30, 255),
    )


def _draw_steam(draw: "ImageDraw.ImageDraw") -> None:
    colour = (170, 195, 220, 255)
    draw.ellipse((5, 11, 14, 19), fill=colour)
    draw.ellipse((10, 8, 19, 16), fill=colour)
    draw.ellipse((13, 12, 21, 19), fill=colour)


def _draw_ice(draw: "ImageDraw.ImageDraw") -> None:
    draw.polygon(
        [(12, 3), (16, 8), (15, 12), (19, 16), (12, 21), (5, 16), (9, 12), (8, 8)],
        fill=(210, 250, 255, 255),
    )


TEST_ICONS = [
    ("00_water.png", _draw_water),
    ("01_life.png", _draw_life),
    ("02_shield.png", _draw_shield),
    ("03_cold.png", _draw_cold),
    ("04_lightning.png", _draw_lightning),
    ("05_arcane.png", _draw_arcane),
    ("06_earth.png", _draw_earth),
    ("07_fire.png", _draw_fire),
    ("08_steam.png", _draw_steam),
    ("09_ice.png", _draw_ice),
]


def generate_test_icons(directory: Path) -> list[Path]:
    """Write the ten reference icons and return their paths in order."""
    directory.mkdir(parents=True, exist_ok=True)
    paths: list[Path] = []
    for name, painter in TEST_ICONS:
        image = Image.new("RGBA", (ICON_SIZE, ICON_SIZE), ICON_BG)
        draw = ImageDraw.Draw(image)
        painter(draw)
        # Guarantee a transparent border ring.
        for i in range(ICON_SIZE):
            image.putpixel((i, 0), ICON_BG)
            image.putpixel((i, ICON_SIZE - 1), ICON_BG)
            image.putpixel((0, i), ICON_BG)
            image.putpixel((ICON_SIZE - 1, i), ICON_BG)
        path = directory / name
        image.save(path)
        paths.append(path)
    return paths


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("inputs", nargs="*", type=Path, help="input PNG files")
    parser.add_argument(
        "--palette",
        type=Path,
        default=DEFAULT_PALETTE,
        help=f"768-byte Diablo II palette (default: {DEFAULT_PALETTE})",
    )
    parser.add_argument("--output", type=Path, required=True, help="output .dc6 file")
    parser.add_argument(
        "--generate-test-icons",
        action="store_true",
        help="create the ten 24x24 test icons and pack them",
    )
    parser.add_argument(
        "--test-icons-dir",
        type=Path,
        default=DEFAULT_TEST_ICONS,
        help=f"where to write generated icons (default: {DEFAULT_TEST_ICONS})",
    )
    args = parser.parse_args(argv)

    try:
        palette = Palette(args.palette)
    except (OSError, ValueError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    inputs = list(args.inputs)
    if args.generate_test_icons:
        inputs.extend(generate_test_icons(args.test_icons_dir))
    if not inputs:
        print("error: no input PNGs (use --generate-test-icons)", file=sys.stderr)
        return 1

    images = []
    for path in inputs:
        try:
            with Image.open(path) as image:
                images.append(image.convert("RGBA"))
        except OSError as exc:
            print(f"error: cannot read {path}: {exc}", file=sys.stderr)
            return 1

    args.output.parent.mkdir(parents=True, exist_ok=True)
    data = build_dc6(images, palette)
    args.output.write_bytes(data)
    print(f"wrote {args.output} ({len(images)} frames, {len(data)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
