#!/usr/bin/env python3
"""Validate a Diablo II .dc6 file and decode its frames back to PNG.

The tool checks the 24-byte header, the frame pointer table and every frame
header (flip == 0, next_block consistency, 3 * 0xEE bytes after the RLE
stream). Frames are then decoded bottom-to-top using the same 768-byte BGR
palette the encoder used: index 0 becomes transparent, indices 1..255 become
opaque RGB.

With --reference-dir the decoded frames are compared against the sorted PNGs
in that directory: frame count, dimensions, alpha mask (reference alpha < 128
iff decoded pixel is transparent) and quantized RGB for every opaque pixel.
Any mismatch makes the process exit non-zero.

Usage:
    python3 tools/dc6_verify.py out.dc6 --palette units_pal.dat \
        --out-dir /tmp/decoded --reference-dir /tmp/magicka_test_icons
"""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

try:
    from PIL import Image
except ImportError:  # pragma: no cover
    sys.exit("Pillow is required: pip install Pillow")

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PALETTE = ROOT / "assets_d2" / "palettes" / "units_pal.dat"

PALETTE_SIZE = 768
HEADER = struct.Struct("<6I")
FRAME_HEADER = struct.Struct("<3I2i3I")
END_OF_LINE = 0x80
FRAME_TERMINATOR = b"\xEE\xEE\xEE"
ALPHA_CUTOFF = 128
EXPECTED_VERSION = 6
MAX_RUN = 127
MAX_REPORTED = 10


class Dc6Error(ValueError):
    """Raised when the file does not follow the DC6 layout."""


class Palette:
    """Diablo II palette with nearest-colour lookup (identical to the encoder)."""

    def __init__(self, path: Path) -> None:
        raw = Path(path).read_bytes()
        if len(raw) != PALETTE_SIZE:
            raise Dc6Error(
                f"{path}: expected {PALETTE_SIZE} bytes, got {len(raw)}"
            )
        self.colors = [
            (raw[i * 3 + 2], raw[i * 3 + 1], raw[i * 3]) for i in range(256)
        ]
        self._cache: dict[tuple[int, int, int], int] = {}

    def color(self, index: int) -> tuple[int, int, int]:
        return self.colors[index]

    def nearest_index(self, rgb: tuple[int, int, int]) -> int:
        cached = self._cache.get(rgb)
        if cached is not None:
            return cached
        r, g, b = rgb
        best_index = 1
        best_distance = None
        for index in range(1, 256):
            pr, pg, pb = self.colors[index]
            distance = (r - pr) ** 2 + (g - pg) ** 2 + (b - pb) ** 2
            if best_distance is None or distance < best_distance:
                best_distance = distance
                best_index = index
                if distance == 0:
                    break
        self._cache[rgb] = best_index
        return best_index


def read_header(data: bytes) -> tuple[int, int, int, int, int, int]:
    if len(data) < HEADER.size:
        raise Dc6Error("file is too short for the 24-byte DC6 header")
    fields = HEADER.unpack_from(data, 0)
    version, flags, encoding, termination, directions, frames_per_dir = fields
    if version != EXPECTED_VERSION:
        raise Dc6Error(f"version is {version}, expected {EXPECTED_VERSION}")
    if termination != 0xEEEEEEEE:
        raise Dc6Error(f"termination is 0x{termination:08X}, expected 0xEEEEEEEE")
    if directions < 1:
        raise Dc6Error(f"directions is {directions}, expected >= 1")
    if frames_per_dir < 1:
        raise Dc6Error(f"frames_per_dir is {frames_per_dir}, expected >= 1")
    return fields


def read_pointers(data: bytes, count: int) -> list[int]:
    table_end = HEADER.size + 4 * count
    if len(data) < table_end:
        raise Dc6Error(
            f"file is too short for {count} frame pointers "
            f"({len(data)} < {table_end})"
        )
    pointers = list(struct.unpack_from(f"<{count}I", data, HEADER.size))
    previous = table_end
    for index, pointer in enumerate(pointers):
        if pointer < table_end:
            raise Dc6Error(
                f"frame {index}: pointer {pointer} overlaps the header/table "
                f"(table ends at {table_end})"
            )
        if pointer + FRAME_HEADER.size > len(data):
            raise Dc6Error(
                f"frame {index}: pointer {pointer} is past the end of the file"
            )
        if pointer < previous:
            raise Dc6Error(
                f"frame {index}: pointer {pointer} is out of order "
                f"(previous frame ends at {previous})"
            )
        previous = pointer
    return pointers


def decode_frame(
    data: bytes, pointer: int, palette: Palette
) -> tuple[Image.Image, dict[str, int]]:
    """Validate one frame header and decode its RLE stream."""
    (
        flip,
        width,
        height,
        offset_x,
        offset_y,
        unknown,
        next_block,
        length,
    ) = FRAME_HEADER.unpack_from(data, pointer)

    if flip != 0:
        raise Dc6Error(f"frame at {pointer}: flip is {flip}, expected 0")
    if width <= 0 or height <= 0:
        raise Dc6Error(f"frame at {pointer}: invalid size {width}x{height}")

    stream_start = pointer + FRAME_HEADER.size
    stream_end = stream_start + length
    if stream_end + len(FRAME_TERMINATOR) > len(data):
        raise Dc6Error(
            f"frame at {pointer}: length {length} runs past the end of the file"
        )
    expected_next = stream_end + len(FRAME_TERMINATOR)
    if next_block != expected_next:
        raise Dc6Error(
            f"frame at {pointer}: next_block is {next_block}, "
            f"expected {expected_next}"
        )
    terminator = data[stream_end : stream_end + len(FRAME_TERMINATOR)]
    if terminator != FRAME_TERMINATOR:
        raise Dc6Error(
            f"frame at {pointer}: missing 3 * 0xEE bytes after the RLE stream "
            f"(got {terminator.hex()})"
        )

    stream = data[stream_start:stream_end]
    image = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    pixels = image.load()
    transparent = (0, 0, 0, 0)

    pos = 0
    row = 0
    x = 0
    while row < height:
        if pos >= len(stream):
            raise Dc6Error(
                f"frame at {pointer}: RLE stream ends at row {row}/{height}"
            )
        byte = stream[pos]
        pos += 1
        if byte == END_OF_LINE:
            row += 1
            x = 0
        elif byte & 0x80:
            count = byte & 0x7F
            if count == 0:
                raise Dc6Error(
                    f"frame at {pointer}: zero-length transparent run "
                    f"at byte {pos - 1}"
                )
            if x + count > width:
                raise Dc6Error(
                    f"frame at {pointer}: transparent run overflows row {row}"
                )
            for offset in range(count):
                pixels[x + offset, height - 1 - row] = transparent
            x += count
        else:
            count = byte
            if count > MAX_RUN:
                raise Dc6Error(
                    f"frame at {pointer}: opaque run of {count} exceeds {MAX_RUN}"
                )
            if pos + count > len(stream):
                raise Dc6Error(
                    f"frame at {pointer}: opaque run truncated at byte {pos - 1}"
                )
            if x + count > width:
                raise Dc6Error(
                    f"frame at {pointer}: opaque run overflows row {row}"
                )
            for offset in range(count):
                index = stream[pos + offset]
                if index == 0:
                    raise Dc6Error(
                        f"frame at {pointer}: palette index 0 in an opaque run"
                    )
                r, g, b = palette.color(index)
                pixels[x + offset, height - 1 - row] = (r, g, b, 255)
            pos += count
            x += count

    if pos != len(stream):
        raise Dc6Error(
            f"frame at {pointer}: {len(stream) - pos} unused RLE bytes after "
            f"the last row"
        )

    stats = {
        "width": width,
        "height": height,
        "length": length,
        "next_block": next_block,
        "offset_x": offset_x,
        "offset_y": offset_y,
        "unknown": unknown,
    }
    return image, stats


def compare_reference(
    reference_dir: Path, decoded: list[Image.Image], palette: Palette
) -> int:
    """Compare decoded frames against sorted reference PNGs. Returns failures."""
    references = sorted(
        path for path in reference_dir.glob("*.png") if path.is_file()
    )
    if len(references) != len(decoded):
        print(
            f"error: {len(references)} reference PNGs but {len(decoded)} "
            f"decoded frames",
            file=sys.stderr,
        )
        return -1

    failures = 0
    for index, (reference_path, image) in enumerate(zip(references, decoded)):
        with Image.open(reference_path) as handle:
            reference = handle.convert("RGBA")
        if reference.size != image.size:
            print(
                f"error: frame {index}: reference {reference.size} vs "
                f"decoded {image.size}",
                file=sys.stderr,
            )
            failures += 1
            continue

        width, height = reference.size
        ref_pixels = reference.load()
        dec_pixels = image.load()
        mismatches: list[str] = []
        mismatch_count = 0
        for y in range(height):
            for x in range(width):
                rr, rg, rb, ra = ref_pixels[x, y]
                dr, dg, db, da = dec_pixels[x, y]
                ref_opaque = ra >= ALPHA_CUTOFF
                dec_opaque = da != 0
                if ref_opaque != dec_opaque:
                    mismatch_count += 1
                    if len(mismatches) < MAX_REPORTED:
                        mismatches.append(
                            f"({x},{y}) alpha ref={ra} decoded={da}"
                        )
                    continue
                if not ref_opaque:
                    continue
                expected = palette.color(palette.nearest_index((rr, rg, rb)))
                if (dr, dg, db) != expected:
                    mismatch_count += 1
                    if len(mismatches) < MAX_REPORTED:
                        mismatches.append(
                            f"({x},{y}) rgb ref={expected} decoded={(dr, dg, db)}"
                        )
        if mismatch_count:
            failures += 1
            print(
                f"error: frame {index} ({reference_path.name}): "
                f"{mismatch_count} mismatched pixels",
                file=sys.stderr,
            )
            for detail in mismatches:
                print(f"  {detail}", file=sys.stderr)

    return failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("dc6_path", type=Path, help="input .dc6 file")
    parser.add_argument(
        "--palette",
        type=Path,
        default=DEFAULT_PALETTE,
        help=f"768-byte Diablo II palette (default: {DEFAULT_PALETTE})",
    )
    parser.add_argument(
        "--out-dir", type=Path, required=True, help="directory for decoded PNGs"
    )
    parser.add_argument(
        "--reference-dir",
        type=Path,
        default=None,
        help="directory of reference PNGs to compare against",
    )
    args = parser.parse_args(argv)

    try:
        data = args.dc6_path.read_bytes()
        palette = Palette(args.palette)
        (
            version,
            flags,
            encoding,
            termination,
            directions,
            frames_per_dir,
        ) = read_header(data)
        count = directions * frames_per_dir
        pointers = read_pointers(data, count)
        decoded = []
        for pointer in pointers:
            image, _ = decode_frame(data, pointer, palette)
            decoded.append(image)
    except (OSError, Dc6Error, struct.error) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    args.out_dir.mkdir(parents=True, exist_ok=True)
    for index, image in enumerate(decoded):
        name = (
            f"frame_{index:03d}.png"
            if directions == 1
            else f"d00_frame_{index:03d}.png"
        )
        image.save(args.out_dir / name)

    print(
        f"ok: {args.dc6_path} version={version} flags={flags} "
        f"encoding={encoding} directions={directions} "
        f"frames_per_dir={frames_per_dir} frames={count}"
    )
    print(f"decoded {count} frames into {args.out_dir}")

    if args.reference_dir is not None:
        if not args.reference_dir.is_dir():
            print(
                f"error: reference dir {args.reference_dir} does not exist",
                file=sys.stderr,
            )
            return 1
        failures = compare_reference(args.reference_dir, decoded, palette)
        if failures < 0:
            print("error: frame count does not match the reference", file=sys.stderr)
            return 1
        if failures:
            print(
                f"error: {failures} frame(s) differ from the reference",
                file=sys.stderr,
            )
            return 1
        print(f"ok: {count} frames match {args.reference_dir}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
