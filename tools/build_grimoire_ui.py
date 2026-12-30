#!/usr/bin/env python3
"""Build the Magicka grimoire backgrounds and skill icons as DC6 assets."""

from __future__ import annotations

import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageEnhance, ImageOps

from vfx_dc6_lib import FastPalette, ROOT, build_dc6_frames

HEADER = struct.Struct("<6I")
FRAME_HEADER = struct.Struct("<3I2i3I")
TILE_SIZES = ((256, 256), (64, 256), (256, 176), (64, 176))
ARCHIVES = ("Patch_D2.mpq", "d2exp.mpq", "d2data.mpq")
ARCHIVE_FILES = {
    "skltree_s_back.dc6": r"DATA\GLOBAL\UI\Spells\skltree_s_back.dc6",
    "SoSkillicon.dc6": r"DATA\GLOBAL\UI\Spells\SoSkillicon.dc6",
    "DrSkillicon.dc6": r"DATA\GLOBAL\UI\Spells\DrSkillicon.dc6",
    "NeSkillicon.dc6": r"DATA\GLOBAL\UI\Spells\NeSkillicon.dc6",
    "AsSkillicon.dc6": r"DATA\GLOBAL\UI\Spells\AsSkillicon.dc6",
}


def _frame_count(data: bytes) -> int:
    if len(data) < HEADER.size:
        raise ValueError("truncated DC6 header")
    directions, per_dir = HEADER.unpack_from(data)[4:6]
    if directions <= 0 or per_dir <= 0:
        raise ValueError(f"invalid DC6 directions/frames: {directions}/{per_dir}")
    count = directions * per_dir
    if HEADER.size + 4 * count > len(data):
        raise ValueError("truncated DC6 frame pointer table")
    return count


def decode_dc6(data: bytes, palette: FastPalette) -> list[Image.Image]:
    count = _frame_count(data)
    frames = []
    for i in range(count):
        pointer = struct.unpack_from("<I", data, HEADER.size + 4 * i)[0]
        if pointer + FRAME_HEADER.size > len(data):
            raise ValueError(f"frame {i}: frame header out of bounds")
        _, width, height, _, _, _, _, length = FRAME_HEADER.unpack_from(data, pointer)
        if not 0 < width <= 4096 or not 0 < height <= 4096:
            raise ValueError(f"frame {i}: invalid dimensions {width}x{height}")
        block_end = pointer + FRAME_HEADER.size + length
        if block_end > len(data):
            raise ValueError(f"frame {i}: pixel stream out of bounds")
        stream = data[pointer + FRAME_HEADER.size:block_end]
        stream_len = len(stream)
        image = Image.new("RGBA", (width, height))
        x = row = pos = 0
        while row < height:
            if pos >= stream_len:
                raise ValueError(f"frame {i}: truncated RLE stream")
            code = stream[pos]; pos += 1
            if code == 0x80:
                row += 1; x = 0
            elif code & 0x80:
                x += code & 0x7F
                if x > width:
                    raise ValueError(f"frame {i}: transparent run past row end")
            else:
                if pos + code > stream_len:
                    raise ValueError(f"frame {i}: truncated RLE colour run")
                colors = stream[pos:pos + code]; pos += code
                for index in colors:
                    if x >= width:
                        raise ValueError(f"frame {i}: pixel run past row end")
                    if index:
                        r, g, b = palette.colors[index]
                        image.putpixel((x, height - 1 - row), (int(r), int(g), int(b), 255))
                    x += 1
        frames.append(image)
    return frames


def frame_blocks(data: bytes) -> list[bytes]:
    count = _frame_count(data)
    pointers = struct.unpack_from(f"<{count}I", data, HEADER.size)
    blocks = []
    for i, pointer in enumerate(pointers):
        if pointer + FRAME_HEADER.size > len(data):
            raise ValueError(f"frame {i}: frame header out of bounds")
        fields = list(FRAME_HEADER.unpack_from(data, pointer))
        length = fields[-1]
        end = pointer + FRAME_HEADER.size + length + 3
        if end > len(data):
            raise ValueError(f"frame {i}: frame block out of bounds")
        blocks.append(data[pointer:end])
    return blocks


def pack_blocks(blocks: list[bytes]) -> bytes:
    cursor = HEADER.size + 4 * len(blocks)
    pointers, packed = [], []
    for block in blocks:
        fields = list(FRAME_HEADER.unpack_from(block))
        fields[6] = cursor + len(block)
        block = FRAME_HEADER.pack(*fields) + block[FRAME_HEADER.size:]
        pointers.append(cursor)
        packed.append(block)
        cursor += len(block)
    header = HEADER.pack(6, 1, 0, 0xEEEEEEEE, 1, len(blocks))
    return header + struct.pack(f"<{len(pointers)}I", *pointers) + b"".join(packed)


def read_mpq(mpqcli: str, filename: str) -> bytes:
    member = ARCHIVE_FILES[filename]
    for archive_name in ARCHIVES:
        archive = ROOT / "game" / archive_name
        result = subprocess.run(
            [mpqcli, "read", str(archive), member], capture_output=True, check=False
        )
        if result.returncode == 0 and result.stdout:
            return result.stdout
    raise RuntimeError(f"could not read {member} from game MPQs")


def group_canvas(frames: list[Image.Image], group: int) -> Image.Image:
    canvas = Image.new("RGBA", (320, 432), (0, 0, 0, 0))
    for i, (width, height) in enumerate(TILE_SIZES):
        tile = frames[group * 4 + i]
        if tile.size != (width, height):
            raise ValueError(f"background frame {group * 4 + i}: expected {width}x{height}, got {tile.size}")
        canvas.paste(tile, ((256 if i & 1 else 0), (256 if i & 2 else 0)))
    return canvas


def split_canvas(image: Image.Image) -> list[Image.Image]:
    return [image.crop((256 if i & 1 else 0, 256 if i & 2 else 0,
                        (256 if i & 1 else 0) + w, (256 if i & 2 else 0) + h))
            for i, (w, h) in enumerate(TILE_SIZES)]


def mirror_marble(target: Image.Image, patch: Image.Image) -> None:
    width, height = patch.size
    for y in range(6, 426, height):
        tile_y = (y - 6) // height
        for x in range(6, 224, width):
            tile_x = (x - 6) // width
            tile = patch
            if tile_x & 1:
                tile = ImageOps.mirror(tile)
            if tile_y & 1:
                tile = ImageOps.flip(tile)
            target.paste(tile.crop((0, 0, min(width, 224 - x), min(height, 426 - y))), (x, y))


def bevel(draw: ImageDraw.ImageDraw, box: tuple[int, int, int, int], fill: tuple[int, int, int, int]) -> None:
    x0, y0, x1, y1 = box
    draw.rectangle(box, fill=(20, 22, 24, 190), outline=(31, 28, 25, 255))
    draw.line((x0 + 1, y1 - 1, x0 + 1, y0 + 1, x1 - 1, y0 + 1), fill=(173, 157, 128, 220), width=1)
    draw.line((x1 - 1, y0 + 2, x1 - 1, y1 - 1, x0 + 2, y1 - 1), fill=(11, 12, 13, 240), width=1)
    draw.rectangle((x0 + 2, y0 + 2, x1 - 2, y1 - 2), fill=fill)
    draw.line((x0 + 3, y1 - 3, x0 + 3, y0 + 3, x1 - 3, y0 + 3), fill=(67, 62, 54, 190))


def etch_socket(image: Image.Image, x: int, y: int) -> None:
    draw = ImageDraw.Draw(image, "RGBA")
    bevel(draw, (x - 1, y - 1, x + 48, y + 48), (31, 30, 29, 135))
    bevel(draw, (x + 49, y + 34, x + 64, y + 49), (18, 19, 20, 220))


def etch_button(image: Image.Image, x: int, y: int) -> None:
    bevel(ImageDraw.Draw(image, "RGBA"), (x, y, x + 33, y + 33), (27, 27, 26, 145))


SKILL_LAYOUT = (
    (16, (0, 1, 2)), (76, (0, 1, 2)), (136, (0, 2)),
    (208, (0, 1, 2)), (272, (0, 1, 2)),
)
MAGICK_LAYOUT = ((16, (0, 1, 2)), (76, (0, 1, 2)), (136, (0, 1, 2)),
                 (198, (0, 2)), (258, (1,)), (318, (0, 2)))
ARCANUM_LAYOUT = ((16, (0, 2)), (76, (0, 2)), (136, (0, 2)))


def decorate_group(canvas: Image.Image, group: int, marble: Image.Image) -> Image.Image:
    result = canvas.copy()
    if group != 0:
        mirror_marble(result, marble)
        layouts = {3: SKILL_LAYOUT, 2: MAGICK_LAYOUT, 1: ARCANUM_LAYOUT}
        if group == 3:
            draw = ImageDraw.Draw(result, "RGBA")
            draw.line((14, 196, 216, 196), fill=(17, 18, 18, 235), width=3)
            draw.line((14, 195, 216, 195), fill=(177, 159, 128, 210), width=1)
        for y, cols in layouts[group]:
            for col in cols:
                etch_socket(result, (15, 84, 153)[col], y)
        if group == 1:
            bevel(ImageDraw.Draw(result, "RGBA"), (14, 206, 216, 368), (24, 24, 23, 185))
        etch_button(result, 15, 381)
        etch_button(result, 179, 381)
    return result


ICON_SOURCES = [
    ("SoSkillicon.dc6", 7), ("DrSkillicon.dc6", 17), ("SoSkillicon.dc6", 5),
    ("SoSkillicon.dc6", 17), ("SoSkillicon.dc6", 12), ("SoSkillicon.dc6", 16), ("SoSkillicon.dc6", 10), ("NeSkillicon.dc6", 26),
    ("DrSkillicon.dc6", 16), ("SoSkillicon.dc6", 22), ("NeSkillicon.dc6", 21),
    ("AsSkillicon.dc6", 15), ("SoSkillicon.dc6", 13), ("SoSkillicon.dc6", 23),
    ("DrSkillicon.dc6", 23), ("SoSkillicon.dc6", 18), ("SoSkillicon.dc6", 15),
    ("SoSkillicon.dc6", 21), ("SoSkillicon.dc6", 20), ("DrSkillicon.dc6", 24),
    ("AsSkillicon.dc6", 12), ("SoSkillicon.dc6", 25), ("SoSkillicon.dc6", 1),
    ("SoSkillicon.dc6", 14), ("AsSkillicon.dc6", 8), ("SoSkillicon.dc6", 27),
]


def make_icon(frame: Image.Image, iron: Image.Image, element: Image.Image | None = None) -> Image.Image:
    icon = Image.new("RGBA", (48, 48), (36, 37, 37, 255))
    pixels = icon.load()
    for y in range(48):
        shade = 33 + (y * 9 // 47)
        for x in range(48):
            pixels[x, y] = (shade, shade + 1, shade + 2, 255)
    artwork = element if element is not None else frame
    artwork = artwork.resize((32, 32) if element is not None else (36, 36), Image.Resampling.NEAREST)
    offset = 8 if element is not None else 6
    icon.alpha_composite(artwork, (offset, offset))
    # Preserve the vanilla iron rim from SoSkillicon frame 0, including its corners.
    icon.paste(iron.crop((0, 0, 48, 6)), (0, 0))
    icon.paste(iron.crop((0, 42, 48, 48)), (0, 42))
    icon.paste(iron.crop((0, 6, 6, 42)), (0, 6))
    icon.paste(iron.crop((42, 6, 48, 42)), (42, 6))
    return icon


def build_icons(vanilla: dict[str, list[Image.Image]], elements: list[Image.Image]) -> list[Image.Image]:
    iron = vanilla["SoSkillicon.dc6"][0].resize((48, 48), Image.Resampling.NEAREST)
    icons = []
    element_frames = (7, 3, 4, 6, 5, 0, 1, 2)
    for index in range(34):
        if index < 8:
            normal = make_icon(iron, iron, elements[element_frames[index]])
            pressed = Image.new("RGBA", normal.size, (20, 20, 20, 255))
            pressed.alpha_composite(normal, (0, 1))
            ImageDraw.Draw(pressed).line((6, 1, 41, 1), fill=(25, 25, 25, 255), width=2)
        else:
            name, skill_index = ICON_SOURCES[index - 8]
            normal = vanilla[name][skill_index * 2].copy()
            pressed = vanilla[name][skill_index * 2 + 1].copy()
        icons.append(normal)
        icons.append(pressed)
        dim = ImageEnhance.Color(normal).enhance(0.25)
        icons.append(ImageEnhance.Brightness(dim).enhance(0.42))
    return icons


def icon_positions(group: int) -> list[tuple[int, int]]:
    layout = {3: SKILL_LAYOUT, 2: MAGICK_LAYOUT, 1: ARCANUM_LAYOUT}[group]
    return [(15 + 69 * col, y) for y, cols in layout for col in cols]


def save_preview(path: Path, back_groups: list[Image.Image], icons: list[Image.Image]) -> None:
    panels = [(0, back_groups[0], 0), (3, back_groups[3], 0),
              (2, back_groups[2], 14), (1, back_groups[1], 28)]
    preview = Image.new("RGBA", (320 * len(panels), 432), (0, 0, 0, 255))
    for panel, (group, background, icon_start) in enumerate(panels):
        preview.paste(background, (panel * 320, 0))
        if group:
            for index, (x, y) in enumerate(icon_positions(group)):
                preview.alpha_composite(icons[(icon_start + index) * 3], (panel * 320 + x, y))
    path.parent.mkdir(parents=True, exist_ok=True)
    preview.convert("RGB").save(path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preview", type=Path, help="write a composited grimoire preview PNG")
    args = parser.parse_args()
    mpqcli = shutil.which("mpqcli")
    if mpqcli is None:
        print("error: mpqcli not found on PATH", file=sys.stderr)
        return 1
    palette = FastPalette(ROOT / "assets_d2/palettes/units_pal.dat")
    try:
        source_back = decode_dc6(read_mpq(mpqcli, "skltree_s_back.dc6"), palette)
        vanilla = {name: decode_dc6(read_mpq(mpqcli, name), palette)
                   for name in ARCHIVE_FILES if name != "skltree_s_back.dc6"}
        elements = decode_dc6((ROOT / "assets_d2/data/global/ui/magicka/elements.dc6").read_bytes(), palette)
    except (OSError, RuntimeError, struct.error, ValueError, IndexError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    if len(source_back) < 16 or len(elements) < 10 or any(
        len(vanilla[name]) <= max(i for n, i in ICON_SOURCES if n == name) * 2 + 1
        for name in vanilla
    ):
        print("error: one or more source DC6 files have too few frames", file=sys.stderr)
        return 1

    source_groups = [group_canvas(source_back, group) for group in range(4)]
    marble = source_groups[1].crop((10, 10, 71, 67))
    rendered_groups = [decorate_group(source_groups[group], group, marble) for group in range(4)]
    generated_back = [tile for group in (rendered_groups[1], rendered_groups[2], rendered_groups[3])
                      for tile in split_canvas(group)]
    encoded_back = frame_blocks(build_dc6_frames([(tile, 5) for tile in generated_back], palette))
    original_blocks = frame_blocks(read_mpq(mpqcli, "skltree_s_back.dc6"))
    back_blocks = original_blocks[:4] + encoded_back

    output_dir = ROOT / "assets_d2/data/global/ui/magicka"
    output_dir.mkdir(parents=True, exist_ok=True)
    (output_dir / "grimoire_back.dc6").write_bytes(pack_blocks(back_blocks))
    icons = build_icons(vanilla, elements)
    (output_dir / "grimoire_icons.dc6").write_bytes(
        build_dc6_frames([(image, 5) for image in icons], palette)
    )
    if args.preview:
        save_preview(args.preview, rendered_groups, icons)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
