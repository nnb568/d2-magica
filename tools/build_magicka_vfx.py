#!/usr/bin/env python3
"""Build the Magicka VFX DC6 sheets and src/shared/vfx_sprites.hpp.

Sources are the extracted Magicka XNB textures (EffectTextures). Three sheets
are produced: beams (16-way rotated strips), particles (animated bursts) and
world (discs, shields, wards, walls).

Usage:
    python3 tools/build_magicka_vfx.py --preview-dir /tmp/magicka_vfx_preview
"""

from __future__ import annotations

import argparse
from pathlib import Path

import numpy as np
from PIL import Image

from vfx_dc6_lib import (
    FastPalette,
    TextureLoader,
    build_dc6_frames,
    emit_vfx_header,
    save_preview_contact,
    tint_boost,
)

ROOT = Path(__file__).resolve().parent.parent
CELL = 32
DECAL_CELL = 128
BEAM_FADE_PX = 6


def add_group(
    frames: list[tuple[Image.Image, int]],
    groups: dict[str, tuple[int, int]],
    name: str,
    imgs: list[Image.Image],
    draw_mode: int,
) -> int:
    """Append (img, draw_mode) pairs and record the group's base/count."""
    base = len(frames)
    for img in imgs:
        frames.append((img.convert("RGBA"), draw_mode))
    groups[name] = (base, len(imgs))
    return base


def rot16(strip_rgba: Image.Image, box_sz: int) -> list[Image.Image]:
    """Center a strip in a box_sz square and return 16 rotations (-22.5 deg steps)."""
    canvas = Image.new("RGBA", (box_sz, box_sz), (0, 0, 0, 0))
    src = strip_rgba.convert("RGBA")
    canvas.alpha_composite(
        src, ((box_sz - src.width) // 2, (box_sz - src.height) // 2)
    )
    return [
        canvas.rotate(-idx * 22.5, resample=Image.BICUBIC, expand=False)
        for idx in range(16)
    ]


def _size(img: Image.Image, size: tuple[int, int]) -> Image.Image:
    return img.convert("RGBA").resize(size, Image.LANCZOS)


def _cell(img: Image.Image, row: int, col: int, cell_px: int = CELL) -> Image.Image:
    return TextureLoader.cell(img, row, col, cell_px)


def _row(img: Image.Image, row: int, rows: int) -> Image.Image:
    height = img.height // rows
    return img.crop((0, row * height, img.width, (row + 1) * height))


def _tint(img: Image.Image, scale) -> Image.Image:
    if isinstance(scale, (int, float)):
        scale = (scale, scale, scale)
    return tint_boost(img, scale)


def _alpha_mul(img: Image.Image, factor: float) -> Image.Image:
    if factor == 1.0:
        return img.convert("RGBA")
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    arr[..., 3] = np.clip(arr[..., 3] * factor, 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def _over(base: Image.Image, top: Image.Image, factor: float = 1.0) -> Image.Image:
    out = base.convert("RGBA").copy()
    layer = _alpha_mul(top, factor)
    if layer.size != out.size:
        layer = _size(layer, out.size)
    out.alpha_composite(layer)
    return out


def _rotate(img: Image.Image, angle: float) -> Image.Image:
    return img.convert("RGBA").rotate(angle, resample=Image.BICUBIC, expand=False)


def _rot_squash(
    img: Image.Image, count: int, size: tuple[int, int]
) -> list[Image.Image]:
    side = max(size)
    src = _size(img, (side, side))
    return [_size(_rotate(src, idx * 360.0 / count), size) for idx in range(count)]


def _pulse(
    img: Image.Image,
    size: tuple[int, int],
    scales: tuple[float, ...] = (0.86, 1.0),
    alphas: tuple[float, ...] = (0.72, 1.0),
) -> list[Image.Image]:
    out = []
    for scale, alpha in zip(scales, alphas):
        w = max(1, int(round(size[0] * scale)))
        h = max(1, int(round(size[1] * scale)))
        canvas = Image.new("RGBA", size, (0, 0, 0, 0))
        canvas.alpha_composite(
            _size(img, (w, h)), ((size[0] - w) // 2, (size[1] - h) // 2)
        )
        out.append(_alpha_mul(canvas, alpha))
    return out


def _end_fade(img: Image.Image, px: int = BEAM_FADE_PX) -> Image.Image:
    """Soft horizontal alpha ramp at both ends so rotated tiles blend."""
    px = max(1, min(px, img.width // 2))
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    ramp = np.linspace(0.0, 1.0, px, dtype=np.float32)
    arr[..., 3][:, :px] *= ramp[None, :]
    arr[..., 3][:, -px:] *= ramp[::-1][None, :]
    return Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGBA")


def _beam_strip_phase(
    img: Image.Image,
    phase: int = 0,
    out_size: tuple[int, int] = (56, 26),
    fade_px: int = 18,
    alpha_mul: float = 1.0,
    rgb_gain: tuple[float, float, float] = (1.0, 1.0, 1.0),
    core_lift: float = 0.0,
    edge_tint: tuple[float, float, float] | None = None,
) -> Image.Image:
    """Extract a flowing beam segment with smooth raised-cosine end ramps.

    Using a wide raised-cosine end fade (fade_px ~ 1/3 of length) eliminates
    the segmented 'beaded' look when stamped along a beam axis, while two
    distinct horizontal crop phases let the client scroll the beam texture
    continuously like Magicka 1's Railgun shader.
    """
    src = img.convert("RGBA")
    w, h = src.size
    crop_w = min(w, max(64, w // 3))
    if w > crop_w:
        x0 = (w // 6 if phase == 0 else w // 2) % max(1, w - crop_w + 1)
    else:
        x0 = 0
    box = src.crop((x0, 0, x0 + crop_w, h))
    resized = _size(box, out_size)
    arr = np.asarray(resized, dtype=np.float32)

    out_h, out_w = arr.shape[:2]
    ys = np.linspace(-1.0, 1.0, out_h, dtype=np.float32)
    v_core = np.clip(1.0 - np.abs(ys) * 1.45, 0.0, 1.0)[:, None]
    v_edge = np.clip(1.0 - np.abs(ys), 0.0, 1.0)[:, None]

    alpha = np.clip(arr[..., 3] / 255.0 * alpha_mul, 0.0, 1.0)
    rgb = arr[..., :3] * np.array(rgb_gain, dtype=np.float32)
    if edge_tint is not None:
        rim = np.clip(1.0 - v_core * 1.15, 0.0, 1.0)[..., None]
        rgb = rgb * (1.0 - 0.45 * rim) + np.array(edge_tint, dtype=np.float32) * (0.45 * rim)
    if core_lift > 0.0:
        lum_mask = np.clip(alpha * 1.25, 0.0, 1.0)
        rgb = rgb + (v_core * lum_mask)[..., None] * core_lift

    # Smooth raised-cosine horizontal fade at both ends so overlapping stamps
    # sum to ~1.0 without visible joints or bright beads.
    fp = max(2, min(fade_px, out_w // 2))
    t = np.linspace(0.0, np.pi, fp, dtype=np.float32)
    ramp = 0.5 - 0.5 * np.cos(t)
    h_mask = np.ones(out_w, dtype=np.float32)
    h_mask[:fp] = ramp
    h_mask[-fp:] = ramp[::-1]

    # Soft top/bottom anti-clip feather so rotated edges stay clean.
    v_mask = np.clip(v_edge * 5.0, 0.0, 1.0)
    alpha = alpha * h_mask[None, :] * v_mask

    arr[..., :3] = np.clip(rgb, 0.0, 255.0)
    arr[..., 3] = np.clip(alpha * 255.0, 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def _beam_glow_strip(
    rgb_color: tuple[float, float, float],
    out_size: tuple[int, int] = (56, 36),
    fade_px: int = 20,
) -> Image.Image:
    """Soft elongated outer halo strip tinted to the base element (Arcane/Life)."""
    w, h = out_size
    yy, xx = np.mgrid[0:h, 0:w]
    ny = (yy - (h - 1) * 0.5) / max((h - 1) * 0.5, 1.0)
    # Soft gaussian cross-section vertically so it forms an ambient aura halo.
    v_glow = np.exp(-2.6 * (ny * ny)).astype(np.float32)
    v_glow *= np.clip((1.0 - np.abs(ny)) * 4.0, 0.0, 1.0)

    fp = max(2, min(fade_px, w // 2))
    t = np.linspace(0.0, np.pi, fp, dtype=np.float32)
    ramp = 0.5 - 0.5 * np.cos(t)
    h_mask = np.ones(w, dtype=np.float32)
    h_mask[:fp] = ramp
    h_mask[-fp:] = ramp[::-1]

    mask = v_glow * h_mask[None, :]
    arr = np.zeros((h, w, 4), dtype=np.uint8)
    for ch in range(3):
        arr[..., ch] = np.clip(rgb_color[ch] * mask, 0.0, 255.0).astype(np.uint8)
    arr[..., 3] = np.clip(mask * 255.0, 0.0, 255.0).astype(np.uint8)
    return Image.fromarray(arr, "RGBA")


def _beam_strip(img: Image.Image, scale: float = 1.0) -> Image.Image:
    """Crop the centred 64x32 beam cross-section and scale to 48x24 * scale."""
    cx, cy = img.width // 2, img.height // 2
    box = img.crop((cx - 32, cy - 16, cx + 32, cy + 16))
    size = (max(2, round(48 * scale)), max(2, round(24 * scale)))
    return _end_fade(_size(box, size), max(2, round(BEAM_FADE_PX * scale)))


def _funnel(img: Image.Image, top: float = 1.0, bottom: float = 0.32) -> Image.Image:
    """Taper rows horizontally to give the tornado a funnel silhouette."""
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    h, w = arr.shape[:2]
    out = np.zeros_like(arr)
    xs = np.arange(w, dtype=np.float32)
    for y in range(h):
        factor = top + (bottom - top) * (y / max(h - 1, 1))
        src = np.clip((xs - w * 0.5) / factor + w * 0.5, 0.0, w - 1.0)
        x0 = np.floor(src).astype(np.int32)
        x1 = np.minimum(x0 + 1, w - 1)
        frac = (src - x0)[:, None]
        edge = np.clip((w * 0.5 * factor - np.abs(xs - w * 0.5)) / max(w * 0.08, 1.0), 0.0, 1.0)
        out[y] = (arr[y, x0] * (1.0 - frac) + arr[y, x1] * frac) * edge[:, None]
    return Image.fromarray(np.clip(out, 0, 255).astype(np.uint8), "RGBA")


def _fresnel(img: Image.Image, power: float = 2.0, floor: float = 0.2) -> Image.Image:
    """Brighten the rim of a dome (fake Fresnel edge glow)."""
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    h, w = arr.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    nx = (xx - (w - 1) / 2.0) / max((w - 1) / 2.0, 1.0)
    ny = (yy - (h - 1) / 2.0) / max((h - 1) / 2.0, 1.0)
    dist = np.sqrt(nx * nx + ny * ny)
    mask = np.clip((1.0 - dist) / 0.14, 0.0, 1.0)
    gain = (floor + (1.0 - floor) * np.clip(dist, 0.0, 1.0)**power) * mask
    arr[..., :3] = np.clip(arr[..., :3] * gain[..., None], 0.0, 255.0)
    arr[..., 3] = np.clip(arr[..., 3] * mask, 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def _radial_fade(img: Image.Image, power: float = 2.0) -> Image.Image:
    """Smooth radial alpha falloff to zero at the image edges."""
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    h, w = arr.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    nx = (xx - (w - 1) * 0.5) / max((w - 1) * 0.5, 1.0)
    ny = (yy - (h - 1) * 0.5) / max((h - 1) * 0.5, 1.0)
    r = np.clip(np.sqrt(nx * nx + ny * ny), 0.0, 1.0)
    falloff = np.clip(1.0 - r, 0.0, 1.0) ** power
    arr[..., 3] = np.clip(arr[..., 3] * falloff, 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def _remap_lightning(img: Image.Image) -> Image.Image:
    arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
    r, g = arr[..., 0], arr[..., 1]
    arr[..., 0] = np.clip(0.75 * r, 0.0, 255.0)
    arr[..., 1] = np.clip(0.55 * r + 0.4 * g, 0.0, 255.0)
    arr[..., 2] = np.clip(r, 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def build_beams(loader: TextureLoader):
    frames: list[tuple[Image.Image, int]] = []
    groups: dict[str, tuple[int, int]] = {}

    # Pure base beams (smooth raised-cosine end ramps avoid beaded joints).
    add_group(
        frames, groups, "BeamArcane",
        rot16(
            _beam_strip_phase(
                loader.tex2d("arcane_beam00"),
                phase=0,
                out_size=(52, 22),
                fade_px=16,
                alpha_mul=1.0,
                rgb_gain=(1.25, 0.72, 0.78),
                core_lift=75.0,
            ),
            60,
        ),
        3,
    )
    add_group(
        frames, groups, "BeamLife",
        rot16(
            _beam_strip_phase(
                loader.tex2d("life_beam00"),
                phase=0,
                out_size=(52, 22),
                fade_px=16,
                alpha_mul=1.0,
                rgb_gain=(0.65, 2.25, 0.58),
                core_lift=70.0,
            ),
            60,
        ),
        3,
    )
    # Soft outer base-element halos (red for Arcane, green for Life) so
    # synergy beams (especially Steam, Cold, Fire, Water) keep their base aura.
    add_group(
        frames, groups, "BeamHaloArcane",
        rot16(_beam_glow_strip((185.0, 26.0, 52.0), (54, 36), fade_px=19), 64),
        3,
    )
    add_group(
        frames, groups, "BeamHaloLife",
        rot16(_beam_glow_strip((32.0, 185.0, 48.0), (54, 36), fade_px=19), 64),
        3,
    )

    # Authentic Magicka 1 Beams.xnb row mapping from Railgun.ELEMENT_OFFSET_LOOKUP:
    # row 0 = Water, row 1 = Cold, row 2 = Fire, row 3 = Lightning,
    # row 6 = Steam, row 7 = Poison.
    beams = loader.tex2d("Beams")
    for name, row, size, box, alpha_mul, gain, core_lift, edge_tint in (
        ("BeamFire", 2, (52, 28), 60, 2.0, (1.45, 1.08, 0.62), 75.0, (255.0, 110.0, 20.0)),
        ("BeamWater", 0, (52, 26), 60, 1.85, (0.85, 1.85, 2.85), 35.0, (35.0, 115.0, 235.0)),
        ("BeamCold", 1, (52, 26), 60, 3.8, (1.25, 1.55, 1.95), 68.0, (125.0, 205.0, 255.0)),
        ("BeamSteam", 6, (54, 34), 64, 2.5, (4.4, 4.4, 4.55), 55.0, (215.0, 222.0, 232.0)),
        ("BeamPoison", 7, (52, 26), 60, 2.0, (0.62, 1.55, 0.42), 48.0, (45.0, 195.0, 40.0)),
        ("BeamLightning", 3, (52, 26), 60, 2.8, (1.25, 0.58, 1.35), 90.0, (220.0, 75.0, 255.0)),
        ("BeamLightningLife", 3, (52, 26), 60, 2.8, (0.72, 1.42, 1.15), 90.0, (110.0, 240.0, 175.0)),
    ):
        strip = _beam_strip_phase(
            _row(beams, row, 8),
            phase=0,
            out_size=size,
            fade_px=16,
            alpha_mul=alpha_mul,
            rgb_gain=gain,
            core_lift=core_lift,
            edge_tint=edge_tint,
        )
        add_group(frames, groups, name, rot16(strip, box), 3)

    lightning_row = _row(beams, 3, 8)
    add_group(
        frames, groups, "LightningBoltA",
        rot16(
            _beam_strip_phase(
                lightning_row,
                phase=0,
                out_size=(52, 22),
                fade_px=13,
                alpha_mul=2.1,
                rgb_gain=(0.95, 0.50, 1.38),
                core_lift=52.0,
                edge_tint=(160.0, 56.0, 250.0),
            ),
            60,
        ),
        3,
    )
    add_group(
        frames, groups, "LightningBoltB",
        rot16(
            _beam_strip_phase(
                lightning_row,
                phase=1,
                out_size=(48, 18),
                fade_px=12,
                alpha_mul=1.55,
                rgb_gain=(0.76, 0.36, 1.18),
                core_lift=24.0,
                edge_tint=(128.0, 42.0, 224.0),
            ),
            60,
        ),
        3,
    )
    add_group(
        frames, groups, "LightningBoltFire",
        rot16(
            _beam_strip_phase(
                lightning_row,
                phase=0,
                out_size=(52, 22),
                fade_px=13,
                alpha_mul=2.1,
                rgb_gain=(1.45, 0.72, 0.62),
                core_lift=52.0,
                edge_tint=(248.0, 118.0, 68.0),
            ),
            60,
        ),
        3,
    )
    add_group(
        frames, groups, "LightningBoltCold",
        rot16(
            _beam_strip_phase(
                lightning_row,
                phase=0,
                out_size=(52, 22),
                fade_px=13,
                alpha_mul=2.1,
                rgb_gain=(0.68, 1.05, 1.48),
                core_lift=52.0,
                edge_tint=(110.0, 185.0, 255.0),
            ),
            60,
        ),
        3,
    )
    return frames, groups


def build_particles(loader: TextureLoader):
    frames: list[tuple[Image.Image, int]] = []
    groups: dict[str, tuple[int, int]] = {}
    a = loader.tex3d("ParticlesA")[0]
    b = loader.tex3d("ParticlesB")
    c = loader.tex3d("ParticlesC")
    d = loader.tex3d("ParticlesD")
    hit = loader.tex2d("LightningHit")
    rain = loader.tex3d("rainSplash")
    portal = loader.tex2d("portal")
    tornado = loader.tex2d("tornado_0")

    # Large, vibrant volumetric Magicka-scale spray & burst sprites.
    # Every spray element gets a tight nozzle tier (*Small / FireTongue) plus a
    # big billowing plume tier, all additive (mode 3) with 3D directional cloud
    # shading so D2's 256-color quantization keeps rich multi-tone volume
    # instead of clamping to a flat 1-color cutout.
    def _volumetric_cloud(
        cell_img: Image.Image,
        size: tuple[int, int],
        rgb_gain: tuple[float, float, float],
        alpha_mul: float = 1.0,
        edge_tint: tuple[float, float, float] | None = None,
        core_lift: float = 0.0,
    ) -> Image.Image:
        src = _size(cell_img, size)
        arr = np.asarray(src.convert("RGBA"), dtype=np.float32)
        h, w = arr.shape[:2]
        yy, xx = np.mgrid[0:h, 0:w]
        nx = (xx - (w - 1) * 0.5) / max((w - 1) * 0.5, 1.0)
        ny = (yy - (h - 1) * 0.5) / max((h - 1) * 0.5, 1.0)
        r = np.clip(np.sqrt(nx * nx + ny * ny), 0.0, 1.0)
        # 3D cloud billow lighting: bright top-left crest, softer shaded lower rim.
        shade = np.clip(1.16 - 0.30 * nx - 0.34 * ny - 0.22 * (r ** 1.6), 0.45, 1.32)
        a_norm = np.clip((arr[..., 3] / 255.0) * alpha_mul, 0.0, 1.0)
        # Keep luminance gradient intact (avoid clamping all channels to 255).
        gain = np.array(rgb_gain, dtype=np.float32)
        rgb = arr[..., :3] * gain * shade[..., None]
        if edge_tint is not None:
            # Blend cool/elemental rim tint toward lower-alpha edges while
            # keeping the puff core bright and fluffy.
            rim = np.clip(1.0 - a_norm * 1.15, 0.0, 1.0)[..., None]
            rgb = rgb * (1.0 - 0.45 * rim) + np.array(edge_tint, dtype=np.float32) * (0.45 * rim)
        if core_lift > 0.0:
            core = np.clip(1.0 - r * 1.25, 0.0, 1.0)[..., None] * (a_norm[..., None] ** 0.7)
            rgb = rgb + core * core_lift
        arr[..., :3] = np.clip(rgb, 0.0, 255.0)
        arr[..., 3] = np.clip(a_norm * 255.0, 0.0, 255.0)
        return Image.fromarray(arr.astype(np.uint8), "RGBA")

    add_group(frames, groups, "FireExpl",
              [_tint(_size(_cell(z, 0, 0), (96, 96)), (1.18, 1.06, 0.88)) for z in d[:8]], 3)
    add_group(frames, groups, "FireSpray", [
        _tint(_size(_cell(z, 0, 4), (88, 88)),
              (1.28, 1.12, 0.82) if idx < 3 else (1.20, 0.96, 0.72))
        for idx, z in enumerate(d[:8])
    ], 3)
    add_group(frames, groups, "FireTongue",
              [_tint(_size(_cell(z, 0, 0), (56, 56)), (1.30, 1.15, 0.85)) for z in b[:4]], 3)

    # Cold: icy sky-blue shaded mist with frosty white core (distinct from Steam).
    add_group(frames, groups, "ColdMist", [
        _volumetric_cloud(
            _cell(z, 0, 1), (92, 92), (0.62, 0.98, 1.48),
            alpha_mul=1.65, edge_tint=(55.0, 125.0, 235.0), core_lift=52.0,
        )
        for z in d[:8]
    ], 3)
    add_group(frames, groups, "ColdSmall", [
        _volumetric_cloud(
            _cell(z, 0, 1), (52, 52), (0.68, 1.04, 1.52),
            alpha_mul=1.70, edge_tint=(65.0, 140.0, 245.0), core_lift=64.0,
        )
        for z in d[:6]
    ], 3)

    # Water: vivid azure-blue pressurized jet with bright cyan-white foam crests.
    add_group(frames, groups, "WaterSplash", [
        _volumetric_cloud(
            _cell(z, 0, 2), (90, 90), (0.36, 0.98, 2.20),
            alpha_mul=1.60, edge_tint=(30.0, 95.0, 220.0), core_lift=40.0,
        )
        for z in d[:6]
    ], 3)
    add_group(frames, groups, "WaterSmall", [
        _volumetric_cloud(
            _cell(z, 0, 2), (52, 52), (0.42, 1.05, 2.25),
            alpha_mul=1.65, edge_tint=(40.0, 115.0, 235.0), core_lift=48.0,
        )
        for z in d[:6]
    ], 3)

    # Steam: lush, turbulent warm-white billowing clouds in additive mode (3)
    # with soft silver-grey volumetric underside shading (never clamped flat).
    add_group(frames, groups, "SteamCloud", [
        _volumetric_cloud(
            _cell(z, 0, 1), (96, 96), (1.02, 1.00, 0.98),
            alpha_mul=1.65, edge_tint=(128.0, 132.0, 140.0), core_lift=46.0,
        )
        for z in d[:8]
    ], 3)
    add_group(frames, groups, "SteamSmall", [
        _volumetric_cloud(
            _cell(z, 0, 1), (54, 54), (1.06, 1.04, 1.02),
            alpha_mul=1.75, edge_tint=(140.0, 142.0, 148.0), core_lift=54.0,
        )
        for z in d[:6]
    ], 3)

    # Poison: vivid emerald-acid toxic green miasma (not muddy yellow-brown).
    add_group(frames, groups, "PoisonCloud", [
        _volumetric_cloud(
            _cell(z, 1, 5), (92, 92), (0.38, 1.52, 0.30),
            alpha_mul=1.45, edge_tint=(28.0, 125.0, 24.0), core_lift=45.0,
        )
        for z in d[:8]
    ], 3)
    add_group(frames, groups, "PoisonSmall", [
        _volumetric_cloud(
            _cell(z, 1, 5), (52, 52), (0.42, 1.62, 0.34),
            alpha_mul=1.55, edge_tint=(36.0, 148.0, 28.0), core_lift=55.0,
        )
        for z in d[:6]
    ], 3)
    add_group(frames, groups, "ArcaneExpl",
              [_size(_cell(z, 1, 1), (88, 88)) for z in d[:8]], 3)
    add_group(frames, groups, "LifeHeal",
              [_size(_cell(z, 0, 3), (72, 72)) for z in d[:6]], 3)
    add_group(frames, groups, "LightningBurst",
              [_tint(_size(_cell(z, 1, 0), (42, 42)), (0.92, 0.72, 1.12)) for z in b[:4]], 3)
    add_group(frames, groups, "LightningHitViolet",
              [_size(_tint(_remap_lightning(hit), (0.95, 0.55, 1.35)), (58, 58))], 3)
    add_group(frames, groups, "LightningHitArcane",
              [_size(_tint(hit, 0.85), (58, 58))], 3)
    # Soft circular violet-lavender source glow matching Magicka Lightning_Source.xml.
    glow_sz = 48
    gy, gx = np.mgrid[0:glow_sz, 0:glow_sz]
    gnx = (gx - (glow_sz - 1) * 0.5) / ((glow_sz - 1) * 0.5)
    gny = (gy - (glow_sz - 1) * 0.5) / ((glow_sz - 1) * 0.5)
    gr = np.clip(np.sqrt(gnx * gnx + gny * gny), 0.0, 1.0)
    gfall = np.clip(1.0 - gr, 0.0, 1.0) ** 2.1
    gcore = np.clip(1.0 - gr * 2.1, 0.0, 1.0) ** 1.6
    garr = np.zeros((glow_sz, glow_sz, 4), dtype=np.uint8)
    garr[..., 0] = np.clip(150.0 * gfall + 75.0 * gcore, 0.0, 255.0).astype(np.uint8)
    garr[..., 1] = np.clip(42.0 * gfall + 115.0 * gcore, 0.0, 255.0).astype(np.uint8)
    garr[..., 2] = np.clip(235.0 * gfall + 20.0 * gcore, 0.0, 255.0).astype(np.uint8)
    garr[..., 3] = np.clip(235.0 * gfall, 0.0, 255.0).astype(np.uint8)
    add_group(frames, groups, "LightningSourceGlow",
              [Image.fromarray(garr, "RGBA")], 3)

    # Raw Magicka rock particles (A(0,7) & D(0,5)) are very dark (RGB ~40) and
    # disappear against D2 grass; lift stone contrast & scale up so boulders read
    # clearly as chunky 3D rocks in flight and on impact.
    def _lit_rock(cell_img: Image.Image, size: tuple[int, int]) -> Image.Image:
        img = _tint(_size(cell_img, size), (2.45, 2.25, 2.05))
        arr = np.asarray(img.convert("RGBA"), dtype=np.float32)
        h, w = arr.shape[:2]
        yy, xx = np.mgrid[0:h, 0:w]
        nx = (xx - (w - 1) * 0.5) / max((w - 1) * 0.5, 1.0)
        ny = (yy - (h - 1) * 0.5) / max((h - 1) * 0.5, 1.0)
        # Subtle top-left directional highlight + bottom-right shade for 3D weight.
        shade = np.clip(1.08 - 0.34 * nx - 0.38 * ny, 0.62, 1.38)[..., None]
        arr[..., :3] = np.clip(arr[..., :3] * shade + 18.0 * (arr[..., 3:4] / 255.0), 0.0, 255.0)
        return Image.fromarray(arr.astype(np.uint8), "RGBA")

    # Authentic Magicka 1 boulder size progression (Earth0..Earth3):
    # 1x = tiny palm-sized pebble, 2x = medium rock, 3-4x = large rock, 5x = huge boulder.
    add_group(frames, groups, "EarthBoulderSmall",
              _rot_squash(_lit_rock(_cell(a, 0, 7), (18, 18)), 8, (18, 18)), 5)
    add_group(frames, groups, "EarthBoulderMed",
              _rot_squash(_lit_rock(_cell(a, 0, 7), (34, 34)), 8, (34, 34)), 5)
    add_group(frames, groups, "EarthBoulder",
              _rot_squash(_lit_rock(_cell(a, 0, 7), (54, 54)), 8, (54, 54)), 5)
    add_group(frames, groups, "EarthBoulderHuge",
              _rot_squash(_lit_rock(_cell(a, 0, 7), (80, 80)), 8, (80, 80)), 5)

    def _magma_tier(sz: int) -> list[Image.Image]:
        base = _lit_rock(_cell(a, 0, 7), (sz, sz))
        return [
            _over(base, _tint(_size(_cell(z, 0, 2), (sz, sz)), (1.75, 0.85, 0.42)), 0.90)
            for z in b[:4]
        ]

    add_group(frames, groups, "MagmaBoulderSmall", _magma_tier(22), 5)
    add_group(frames, groups, "MagmaBoulderMed", _magma_tier(40), 5)
    add_group(frames, groups, "MagmaBoulder", _magma_tier(68), 5)

    add_group(frames, groups, "EarthDebrisSmall",
              [_tint(_size(_cell(z, 0, 5), (28, 28)), (2.75, 2.45, 2.10)) for z in d[:5]], 5)
    add_group(frames, groups, "EarthDebris",
              [_tint(_size(_cell(z, 0, 5), (76, 76)), (2.75, 2.45, 2.10)) for z in d[:5]], 5)
    add_group(frames, groups, "IceShard",
              rot16(_build_ice_shard_spear(), 52), 3)
    add_group(frames, groups, "IceBoulderSmall",
              [_tint(_size(_cell(a, 5, 4), (20, 20)), (0.92, 1.04, 1.25))], 5)
    add_group(frames, groups, "IceBoulderMed",
              [_tint(_size(_cell(a, 5, 4), (38, 38)), (0.92, 1.04, 1.25))], 5)
    add_group(frames, groups, "IceBoulder",
              [_tint(_size(_cell(a, 5, 4), (66, 66)), (0.92, 1.04, 1.25))], 5)
    add_group(frames, groups, "Sparkles",
              [_size(_cell(z, 0, 4), (32, 32)) for z in b[:4]], 3)
    add_group(frames, groups, "RainSplash", [
        _size(z.crop((0, 0, 64, 64)), (24, 16)) for z in rain[:4]
    ], 3)
    add_group(frames, groups, "PortalBlue",
              [_size(portal.crop((0, 0, 128, 256)), (64, 80))], 3)
    add_group(frames, groups, "PortalOrange",
              [_size(portal.crop((128, 0, 256, 256)), (64, 80))], 3)
    add_group(frames, groups, "Tornado", [
        _size(_tint(_funnel(tornado.crop((0, i * 64, 256, i * 64 + 256))), 2.2),
              (64, 96))
        for i in range(4)
    ], 3)

    # Authentic Magicka 1 Push_Area.xml / Push_Force.xml dust & wind sprites:
    # - Particle 69 == ParticlesB cell (0,5): billowing warm earthy tan-grey dust puff
    # - Particle 5  == ParticlesA cell (0,5): directional air/wind blast wedge
    bayer4 = (np.array([
        [0, 8, 2, 10],
        [12, 4, 14, 6],
        [3, 11, 1, 9],
        [15, 7, 13, 5],
    ], dtype=np.float32) / 16.0 - 0.5)

    def _push_dust_puff(
        cell_img: Image.Image,
        size: tuple[int, int],
        peak_rgb: tuple[float, float, float],
        rot_deg: float = 0.0,
        flip_x: bool = False,
    ) -> Image.Image:
        src = cell_img.convert("RGBA")
        if flip_x:
            src = src.transpose(Image.FLIP_LEFT_RIGHT)
        if rot_deg != 0.0:
            src = src.rotate(rot_deg, resample=Image.BICUBIC, expand=False)
        src = _size(src, size)
        arr = np.asarray(src, dtype=np.float32)
        h, w = arr.shape[:2]
        yy, xx = np.mgrid[0:h, 0:w]
        nx = (xx - (w - 1) * 0.5) / max((w - 1) * 0.5, 1.0)
        ny = (yy - (h - 1) * 0.5) / max((h - 1) * 0.5, 1.0)
        r = np.clip(np.sqrt(nx * nx + ny * ny), 0.0, 1.0)
        # Extract cloud texture density from source RGB+alpha, normalize gently
        # so warm earthy dust reads cleanly in additive mode without clipping.
        luma = (0.30 * arr[..., 0] + 0.58 * arr[..., 1] + 0.12 * arr[..., 2]) / 255.0
        alpha = arr[..., 3] / 255.0
        density = luma * (0.45 + 0.55 * alpha)
        dmax = float(np.percentile(density, 99.0)) if density.size else 1.0
        density = np.clip(density / max(dmax, 0.08), 0.0, 1.0)
        # Smooth radial feathering + 3D top-left billow lighting.
        radial = np.clip(1.0 - r * r, 0.0, 1.0) ** 0.72
        shade = np.clip(1.10 - 0.18 * nx - 0.22 * ny, 0.68, 1.24)
        mask = np.clip((density ** 0.85) * radial * shade, 0.0, 1.0)
        # Subtle 4x4 Bayer dithering near additive cutoff for feather-soft edges.
        dither = bayer4[yy % 4, xx % 4] * 0.085
        mask = np.clip(mask + dither * np.clip(mask * 3.0, 0.0, 1.0), 0.0, 1.0)
        out = np.zeros((h, w, 4), dtype=np.uint8)
        out[..., 0] = np.clip(mask * peak_rgb[0], 0.0, 255.0).astype(np.uint8)
        out[..., 1] = np.clip(mask * peak_rgb[1], 0.0, 255.0).astype(np.uint8)
        out[..., 2] = np.clip(mask * peak_rgb[2], 0.0, 255.0).astype(np.uint8)
        out[..., 3] = 255
        return Image.fromarray(out, "RGBA")

    dust_sources = [
        (_cell(b[0], 0, 5), 0.0, False),
        (_cell(b[1], 0, 5), 35.0, False),
        (_cell(b[2], 0, 5), -28.0, False),
        (_cell(b[0], 0, 5), 95.0, True),
    ]
    add_group(frames, groups, "PushDustSmall", [
        _push_dust_puff(c_img, (56, 56), (56.0, 50.0, 40.0), rot, flp)
        for c_img, rot, flp in dust_sources
    ], 3)
    add_group(frames, groups, "PushDustMed", [
        _push_dust_puff(c_img, (80, 80), (58.0, 52.0, 42.0), rot + 20.0, flp)
        for c_img, rot, flp in dust_sources
    ], 3)
    add_group(frames, groups, "PushDustLarge", [
        _push_dust_puff(c_img, (102, 102), (50.0, 44.0, 36.0), rot - 15.0, flp)
        for c_img, rot, flp in dust_sources
    ], 3)
    add_group(frames, groups, "PushDustFade", [
        _push_dust_puff(c_img, (112, 112), (34.0, 30.0, 24.0), rot + 45.0, not flp)
        for c_img, rot, flp in dust_sources
    ], 3)
    # Cool pale silver-blue-grey leading air gust (Push_Force.xml Emitter 3:
    # Hue=160, Sat=0.45) for crisp wind punch ahead of the earthy dust cloud.
    add_group(frames, groups, "PushAirGust", [
        _push_dust_puff(c_img, (68, 68), (54.0, 62.0, 70.0), rot + 15.0, flp)
        for c_img, rot, flp in dust_sources
    ], 3)

    # Directional air-cone blast from ParticlesA cell (0,5) (Particle 5 in
    # Push_Force.xml). Source points downward (+Y), rotate +90 so it points +X
    # for rot16's 16-direction convention.
    wind_raw = _cell(a, 0, 5).rotate(90, resample=Image.BICUBIC, expand=False)
    wind_arr = np.asarray(_size(wind_raw, (68, 44)).convert("RGBA"), dtype=np.float32)
    wh, ww = wind_arr.shape[:2]
    wyy, wxx = np.mgrid[0:wh, 0:ww]
    wluma = (0.30 * wind_arr[..., 0] + 0.58 * wind_arr[..., 1] + 0.12 * wind_arr[..., 2]) / 255.0
    walpha = wind_arr[..., 3] / 255.0
    wdens = wluma * (0.4 + 0.6 * walpha)
    wdmax = float(np.percentile(wdens, 99.0)) if wdens.size else 1.0
    wdens = np.clip(wdens / max(wdmax, 0.08), 0.0, 1.0)
    wx = (wxx - (ww - 1) * 0.5) / max((ww - 1) * 0.5, 1.0)
    wy = (wyy - (wh - 1) * 0.5) / max((wh - 1) * 0.5, 1.0)
    wrad = np.clip(1.0 - (wx * wx + wy * wy), 0.0, 1.0) ** 0.55
    wmask = np.clip(wdens * wrad, 0.0, 1.0)
    wind_out = np.zeros((wh, ww, 4), dtype=np.uint8)
    wind_out[..., 0] = np.clip(wmask * 86.0, 0.0, 255.0).astype(np.uint8)
    wind_out[..., 1] = np.clip(wmask * 92.0, 0.0, 255.0).astype(np.uint8)
    wind_out[..., 2] = np.clip(wmask * 98.0, 0.0, 255.0).astype(np.uint8)
    wind_out[..., 3] = np.clip(wmask * 255.0, 0.0, 255.0).astype(np.uint8)
    add_group(frames, groups, "PushWindCone",
              rot16(Image.fromarray(wind_out, "RGBA"), 80), 3)
    return frames, groups


def _build_ice_shard_spear(width: int = 50, height: int = 18) -> Image.Image:
    """Razor-sharp Magicka 1 icicle needle pointing +X (right)."""
    arr = np.zeros((height, width, 4), dtype=np.float32)
    yy, xx = np.mgrid[0:height, 0:width]
    cy = (height - 1) * 0.5
    # Pointed tip at right (x=47), widest shoulder at x=33, tapering tail to x=2.
    tip_x = width - 2.5
    shoulder_x = width * 0.67
    half_w = np.where(
        xx <= shoulder_x,
        0.5 + 4.4 * np.clip((xx - 2.0) / max(shoulder_x - 2.0, 1.0), 0.0, 1.0) ** 0.72,
        4.9 * np.clip((tip_x - xx) / max(tip_x - shoulder_x, 1.0), 0.0, 1.0) ** 0.90,
    )
    inside = (xx >= 2) & (xx <= tip_x) & (np.abs(yy - cy) <= half_w)
    ny = (yy - cy) / np.maximum(half_w, 0.5)
    nx = np.clip((xx - 2.0) / max(tip_x - 2.0, 1.0), 0.0, 1.0)
    # Upper facet lit bright cyan-white, lower facet cooler electric blue, hot core ridge.
    facet = np.where(ny < 0.0, 1.18, 0.76)
    ridge = np.exp(-(ny / 0.28) ** 2)
    tip_glow = np.exp(-((tip_x - xx) / 7.5) ** 2) * np.exp(-(ny / 0.75) ** 2)
    alpha = np.clip((1.0 - np.abs(ny) * 0.92), 0.0, 1.0) * (0.28 + 0.72 * nx)
    # Faint cyan-greenish edge glow just like Magicka 1's ice projectile streaks.
    arr[..., 0] = (92.0 * facet + 145.0 * ridge + 185.0 * tip_glow) * (0.45 + 0.55 * nx)
    arr[..., 1] = (205.0 * facet + 120.0 * ridge + 150.0 * tip_glow) * (0.55 + 0.45 * nx)
    arr[..., 2] = (240.0 * facet + 90.0 * ridge + 120.0 * tip_glow) * (0.55 + 0.45 * nx)
    arr[..., 3] = np.where(inside, np.clip(alpha * 255.0, 0.0, 255.0), 0.0)
    # Soft outer glow halo around the blade tip.
    halo_d = np.sqrt(((xx - shoulder_x * 1.12) / 14.0) ** 2 + ((yy - cy) / 5.2) ** 2)
    halo = np.exp(-halo_d * halo_d * 2.2)
    arr[..., 0] = np.clip(arr[..., 0] + halo * 55.0, 0.0, 255.0)
    arr[..., 1] = np.clip(arr[..., 1] + halo * 135.0, 0.0, 255.0)
    arr[..., 2] = np.clip(arr[..., 2] + halo * 145.0, 0.0, 255.0)
    arr[..., 3] = np.clip(np.maximum(arr[..., 3], halo * 115.0), 0.0, 255.0)
    return Image.fromarray(arr.astype(np.uint8), "RGBA")


def _draw_crystal_pillar(
    canvas: np.ndarray,
    grain: np.ndarray,
    base_x: float,
    base_y: float,
    half_base: float,
    height_px: float,
    lean_x: float,
    ridge_bias: float,
    palette_mode: str,
) -> None:
    """Rasterizes a sharp 3D-faceted pyramidal stone or ice pillar onto RGBA canvas."""
    h, w = canvas.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w]
    tip_x = base_x + lean_x
    tip_y = base_y - height_px
    # Vertical progress u: 0 at base, 1 at tip.
    u = (base_y - yy) / max(height_px, 1.0)
    center_x = base_x + lean_x * u
    # Taper with slight natural cragginess for stone.
    u_pos = np.maximum(u, 0.0)
    if palette_mode == "stone":
        crag = 0.08 * np.sin(u_pos * 13.0 + base_x * 0.7) + 0.05 * np.cos(u_pos * 23.0 + lean_x)
        half_w = half_base * np.clip(1.0 - u_pos ** 1.15 + crag * (1.0 - u_pos), 0.0, 1.3)
    else:
        half_w = half_base * np.clip(1.0 - u_pos ** 1.05, 0.0, 1.1)
    # Slightly curved bottom edge so the pillar sits naturally in the dirt.
    dx = xx - center_x
    bottom_y = base_y + (1.0 - (dx / np.maximum(half_base, 1.0)) ** 2) * 3.5
    mask = (u >= 0.0) & (u <= 1.0) & (yy <= bottom_y) & (np.abs(dx) <= half_w)
    if not mask.any():
        return
    # Ridge position splits lit left facet vs cool shaded right facet.
    ridge_x = center_x + ridge_bias * half_w
    left_face = xx <= ridge_x
    edge_dist = np.abs(xx - ridge_x) / np.maximum(half_w, 0.5)
    ridge_hl = np.exp(-(edge_dist / 0.19) ** 2)
    rim_ao = np.clip((half_w - np.abs(dx)) / 2.2, 0.25, 1.0)
    g = grain[mask]
    if palette_mode == "stone":
        # Authentic Magicka 1 grey-brown granite pillar with warm sunlit left face.
        lit = np.where(left_face[mask], 1.18 + 0.20 * u[mask], 0.58 + 0.16 * u[mask])
        lit *= rim_ao[mask]
        lit += 0.34 * ridge_hl[mask] * (0.4 + 0.6 * u[mask])
        r = (118.0 + 46.0 * g) * lit
        gr = (104.0 + 40.0 * g) * lit
        b = (92.0 + 34.0 * g) * lit
        # Subtle moss/dust darkening at very bottom.
        foot = np.clip(u[mask] / 0.22, 0.55, 1.0)
        canvas[mask, 0] = np.clip(r * foot, 18.0, 240.0)
        canvas[mask, 1] = np.clip(gr * foot, 18.0, 232.0)
        canvas[mask, 2] = np.clip(b * foot, 16.0, 224.0)
        canvas[mask, 3] = 255.0
    else:
        # Authentic faceted crystalline cyan-white ice spire.
        lit = np.where(left_face[mask], 1.12 + 0.28 * u[mask], 0.66 + 0.22 * u[mask])
        lit *= rim_ao[mask]
        spec = ridge_hl[mask] * (0.5 + 0.5 * u[mask])
        r = (76.0 + 62.0 * g) * lit + 150.0 * spec + 65.0 * (u[mask] ** 2.2)
        gr = (176.0 + 52.0 * g) * lit + 95.0 * spec + 45.0 * (u[mask] ** 2.0)
        b = (224.0 + 30.0 * g) * lit + 45.0 * spec + 25.0 * (u[mask] ** 1.8)
        canvas[mask, 0] = np.clip(r, 40.0, 255.0)
        canvas[mask, 1] = np.clip(gr, 110.0, 255.0)
        canvas[mask, 2] = np.clip(b, 165.0, 255.0)
        canvas[mask, 3] = 255.0


def _build_wall_pillars(earth_tex: Image.Image, palette_mode: str) -> list[Image.Image]:
    """3 jagged Magicka 1 stone/ice wall spire clusters (56x68, opaque)."""
    w, h = 56, 68
    grain = np.asarray(_size(earth_tex, (w, h)).convert("L"), dtype=np.float32) / 255.0
    configs = [
        # (back side spike, side spike, main tall pillar)
        [(18, 56, 9, 34, -4, -0.2), (39, 57, 10, 38, 4, -0.1), (28, 60, 14, 52, -2, -0.22)],
        [(16, 57, 10, 37, -3, -0.18), (40, 56, 9, 32, 5, -0.12), (29, 60, 15, 55, 2, -0.20)],
        [(20, 57, 11, 41, -5, -0.15), (38, 58, 10, 36, 3, -0.25), (27, 60, 13, 49, 1, -0.22)],
    ]
    out: list[Image.Image] = []
    yy, xx = np.mgrid[0:h, 0:w]
    for cfg in configs:
        canvas = np.zeros((h, w, 4), dtype=np.float32)
        # Compact rubble / frost base mound so pillars emerge cleanly from the ground.
        mound = (((xx - 28.0) / 23.0) ** 2 + ((yy - 58.0) / 7.5) ** 2) <= 1.0
        if palette_mode == "stone":
            m_lit = np.clip(0.85 - (xx - 28.0) * 0.015 - (yy - 58.0) * 0.04, 0.35, 1.15)
            canvas[mound, 0] = np.clip((68.0 + 38.0 * grain[mound]) * m_lit[mound], 20.0, 165.0)
            canvas[mound, 1] = np.clip((60.0 + 32.0 * grain[mound]) * m_lit[mound], 18.0, 150.0)
            canvas[mound, 2] = np.clip((52.0 + 26.0 * grain[mound]) * m_lit[mound], 16.0, 135.0)
            canvas[mound, 3] = 255.0
        else:
            m_lit = np.clip(0.95 - (xx - 28.0) * 0.012 - (yy - 58.0) * 0.03, 0.55, 1.25)
            canvas[mound, 0] = np.clip((125.0 + 45.0 * grain[mound]) * m_lit[mound], 60.0, 235.0)
            canvas[mound, 1] = np.clip((195.0 + 35.0 * grain[mound]) * m_lit[mound], 125.0, 252.0)
            canvas[mound, 2] = np.clip((230.0 + 22.0 * grain[mound]) * m_lit[mound], 170.0, 255.0)
            canvas[mound, 3] = 255.0
        for bx, by, hb, hp, lean, bias in cfg:
            _draw_crystal_pillar(canvas, grain, bx, by, hb, hp, lean, bias, palette_mode)
        out.append(Image.fromarray(canvas.astype(np.uint8), "RGBA"))
    return out


def build_world(loader: TextureLoader):
    frames: list[tuple[Image.Image, int]] = []
    groups: dict[str, tuple[int, int]] = {}
    disc = loader.tex2d("ArcaneDisc")
    shield = loader.tex2d("shield")
    buffs = loader.tex2d("Buffs")
    decals = loader.tex2d("decals")
    a = loader.tex3d("ParticlesA")[0]
    b = loader.tex3d("ParticlesB")
    c = loader.tex3d("ParticlesC")
    d = loader.tex3d("ParticlesD")
    earth = loader.tex2d("earthSelfTest")

    small, large = [], []
    for row in range(8):
        ring = _row(disc, row, 8)
        if row in (1, 6, 7):
            ring = _tint(ring, 1.25)
        small.append(_size(ring, (64, 36)))
        large.append(_size(ring, (128, 72)))
    add_group(frames, groups, "DiscSmall", small, 3)
    add_group(frames, groups, "DiscLarge", large, 3)

    # Authentic Magicka golden-amber energy dome textures (warm gold tint,
    # hemispherical dome glow without a cyan cast or opaque center emblem).
    personal_dome = _tint(_fresnel(_size(shield, (84, 76)), power=1.8, floor=0.14),
                          (1.48, 1.12, 0.42))
    add_group(frames, groups, "ShieldPersonal", _pulse(personal_dome, (84, 76)), 3)

    sphere_raw = _size(shield, (248, 180))
    sphere_arr = np.asarray(sphere_raw.convert("RGBA"), dtype=np.float32)
    sh, sw = sphere_arr.shape[:2]
    syy, sxx = np.mgrid[0:sh, 0:sw]
    # Center the dome slightly lower so the upper hemisphere arches cleanly over
    # the isometric ground ellipse.
    snx = (sxx - (sw - 1) * 0.5) / max((sw - 1) * 0.48, 1.0)
    sny = (syy - (sh - 1) * 0.62) / max((sh - 1) * 0.58, 1.0)
    # Upper half uses a hemispherical radius; lower half squashes into the
    # isometric floor rim.
    sny_eff = np.where(sny > 0.0, sny * 1.55, sny)
    sdist = np.sqrt(snx * snx + sny_eff * sny_eff)
    smask = np.clip((1.0 - sdist) / 0.10, 0.0, 1.0)
    srim = (0.14 + 0.86 * (np.clip(sdist, 0.0, 1.0) ** 2.3)) * smask
    # Warm Magicka shield gold: bright golden rim, subtle translucent interior.
    sphere_arr[..., 0] = np.clip(sphere_arr[..., 0] * 1.55 * srim + 85.0 * (srim ** 2.0), 0.0, 255.0)
    sphere_arr[..., 1] = np.clip(sphere_arr[..., 1] * 1.18 * srim + 62.0 * (srim ** 2.0), 0.0, 255.0)
    sphere_arr[..., 2] = np.clip(sphere_arr[..., 2] * 0.44 * srim + 20.0 * (srim ** 2.0), 0.0, 255.0)
    sphere_arr[..., 3] = np.clip(sphere_arr[..., 3] * smask, 0.0, 255.0)
    sphere_dome = Image.fromarray(sphere_arr.astype(np.uint8), "RGBA")
    add_group(frames, groups, "ShieldSphere",
              _pulse(sphere_dome, (248, 180), scales=(0.97, 1.0), alphas=(0.86, 1.0)), 3)

    add_group(frames, groups, "ShieldRune",
              [_size(_cell(z, 1, 7), (40, 40)) for z in c[:4]], 3)

    wards = (
        ("WardRingShield", 1, (0.45, 1.15, 1.35)),
        ("WardRingFire", 2, (1.55, 0.85, 0.35)),
        ("WardRingCold", 3, (0.4, 0.78, 1.6)),
        ("WardRingLightning", 1, (1.25, 0.6, 1.6)),
        ("WardRingLife", 2, (0.5, 1.4, 0.6)),
        ("WardRingArcane", 3, (1.6, 0.45, 0.55)),
    )
    for name, cell_index, scale in wards:
        band = _size(buffs.crop((cell_index * 128, 0, (cell_index + 1) * 128, 128)),
                     (80, 44))
        add_group(frames, groups, name, [_tint(band, scale)], 3)

    add_group(frames, groups, "StoneWall",
              _build_wall_pillars(earth, "stone"), 5)
    add_group(frames, groups, "IceWall",
              _build_wall_pillars(earth, "ice"), 5)

    # Authentic Magicka 1 spell mines: solid dark charcoal/stone beveled ground
    # discs with a bright glowing core orb (NOT hollow neon red rings).
    def _build_mine_frames(core_rgb: tuple[float, float, float],
                           rim_rgb: tuple[float, float, float]) -> list[Image.Image]:
        w, h = 58, 34
        yy, xx = np.mgrid[0:h, 0:w]
        nx = (xx - (w - 1) * 0.5) / ((w - 1) * 0.46)
        ny = (yy - (h - 1) * 0.5) / ((h - 1) * 0.44)
        # Slight vertical bevel thickness (disc sits on the ground).
        dist_top = np.sqrt(nx * nx + ((ny + 0.08) * 1.05) ** 2)
        dist_bot = np.sqrt(nx * nx + ((ny - 0.14) * 1.02) ** 2)
        # Subtle stone grain noise from earthSelfTest texture.
        grain = np.asarray(_size(earth, (w, h)).convert("L"), dtype=np.float32) / 255.0
        out = []
        for pulse_k in (0.86, 1.05):
            arr = np.zeros((h, w, 4), dtype=np.float32)
            # Base side-wall bevel (darker charcoal beneath top face).
            side_mask = (dist_bot <= 1.0) & (dist_top > 0.94)
            arr[side_mask, 0] = 30.0 + 18.0 * grain[side_mask]
            arr[side_mask, 1] = 28.0 + 16.0 * grain[side_mask]
            arr[side_mask, 2] = 26.0 + 15.0 * grain[side_mask]
            arr[side_mask, 3] = 255.0
            # Top dark stone plate with subtle beveled lighting.
            top_mask = dist_top <= 0.96
            light = np.clip(1.06 - 0.25 * nx - 0.30 * ny, 0.65, 1.32)
            ring_groove = np.exp(-((dist_top - 0.70) / 0.09) ** 2)
            base_val = (56.0 + 26.0 * grain) * light * (1.0 - 0.38 * ring_groove)
            arr[top_mask, 0] = base_val[top_mask] * 1.04
            arr[top_mask, 1] = base_val[top_mask] * 0.98
            arr[top_mask, 2] = base_val[top_mask] * 0.92
            arr[top_mask, 3] = 255.0
            # Subtle elemental tint around the inner collar.
            collar = np.exp(-((dist_top - 0.40) / 0.16) ** 2) * top_mask
            arr[..., 0] = np.clip(arr[..., 0] + collar * rim_rgb[0] * 0.55 * pulse_k, 0.0, 255.0)
            arr[..., 1] = np.clip(arr[..., 1] + collar * rim_rgb[1] * 0.55 * pulse_k, 0.0, 255.0)
            arr[..., 2] = np.clip(arr[..., 2] + collar * rim_rgb[2] * 0.55 * pulse_k, 0.0, 255.0)
            # Bright glowing central core crystal (white-hot center -> elemental halo).
            core_r = np.sqrt((nx * 1.0) ** 2 + ((ny + 0.08) * 1.15) ** 2)
            halo = np.exp(-(core_r / (0.34 * pulse_k)) ** 2) * top_mask
            hot = np.exp(-(core_r / (0.19 * pulse_k)) ** 2) * top_mask
            arr[..., 0] = np.clip(arr[..., 0] + halo * core_rgb[0] + hot * 235.0, 0.0, 255.0)
            arr[..., 1] = np.clip(arr[..., 1] + halo * core_rgb[1] + hot * 235.0, 0.0, 255.0)
            arr[..., 2] = np.clip(arr[..., 2] + halo * core_rgb[2] + hot * 235.0, 0.0, 255.0)
            out.append(Image.fromarray(arr.astype(np.uint8), "RGBA"))
        return out

    add_group(frames, groups, "ArcaneMine",
              _build_mine_frames((255.0, 88.0, 110.0), (200.0, 45.0, 55.0)), 5)
    add_group(frames, groups, "LifeMine",
              _build_mine_frames((120.0, 255.0, 125.0), (50.0, 195.0, 70.0)), 5)
    add_group(frames, groups, "GreasePuddle",
              [_size(_cell(decals, 4, 0, DECAL_CELL), (112, 64))], 2)
    add_group(frames, groups, "Vortex",
              _rot_squash(_cell(a, 3, 4), 8, (96, 56)), 3)
    pent = np.asarray(_size(_cell(decals, 4, 2, DECAL_CELL), (112, 64)), dtype=np.float32)
    lum = pent[..., :3].max(axis=-1, keepdims=True) / 255.0
    a_f = pent[..., 3:4] / 255.0
    pent[..., :3] = np.clip((lum * 255.0 + (1.0 - lum) * 70.0) * a_f * np.array([1.2, 0.65, 1.5]), 0.0, 255.0)
    pent[..., 3] = 255.0
    add_group(frames, groups, "Pentagram", [Image.fromarray(pent.astype(np.uint8), "RGBA")], 3)
    # Authentic Magicka 1 Push_Area.xml shockwave ring (Particle 70 ==
    # ParticlesB cell (0,6)): 8 progressive expanding isometric rings growing
    # smoothly from 60x32 up to 244x126 (within D2's 256px DC6 cell cap) and
    # fading from crisp silver-white air compression to soft mist.
    ring_src = _cell(b[0], 0, 6).convert("RGBA")
    ring_hi = _cell(a, 0, 6).convert("RGBA")
    bayer4_w = (np.array([
        [0, 8, 2, 10],
        [12, 4, 14, 6],
        [3, 11, 1, 9],
        [15, 7, 13, 5],
    ], dtype=np.float32) / 16.0 - 0.5)
    push_ring_frames: list[Image.Image] = []
    ring_specs = (
        ((64, 34),  (104.0, 102.0, 96.0)),
        ((90, 46),  (98.0, 96.0, 90.0)),
        ((118, 60), (88.0, 86.0, 80.0)),
        ((146, 76), (76.0, 74.0, 68.0)),
        ((172, 90), (64.0, 62.0, 56.0)),
        ((198, 102), (52.0, 50.0, 46.0)),
        ((222, 114), (40.0, 38.0, 35.0)),
        ((244, 126), (30.0, 29.0, 26.0)),
    )
    for idx, (sz, peak) in enumerate(ring_specs):
        base_r = np.asarray(_size(ring_src, sz), dtype=np.float32)
        hi_r = np.asarray(_size(ring_hi, sz), dtype=np.float32)
        # Blend soft ParticlesB ring with crisp ParticlesA ring highlight early.
        hi_w = max(0.0, 0.45 - idx * 0.06)
        bluma = (base_r[..., 0] + base_r[..., 1] + base_r[..., 2]) / (3.0 * 255.0)
        hluma = (hi_r[..., 0] + hi_r[..., 1] + hi_r[..., 2]) / (3.0 * 255.0)
        dens = np.clip(bluma * (1.0 - hi_w) + hluma * hi_w, 0.0, 1.0)
        dmax = float(np.percentile(dens, 99.5)) if dens.size else 1.0
        dens = np.clip(dens / max(dmax, 0.1), 0.0, 1.0)
        rh, rw = dens.shape
        ryy, rxx = np.mgrid[0:rh, 0:rw]
        dith = bayer4_w[ryy % 4, rxx % 4] * 0.07
        dens = np.clip(dens + dith * np.clip(dens * 3.0, 0.0, 1.0), 0.0, 1.0)
        rout = np.zeros((rh, rw, 4), dtype=np.uint8)
        rout[..., 0] = np.clip(dens * peak[0], 0.0, 255.0).astype(np.uint8)
        rout[..., 1] = np.clip(dens * peak[1], 0.0, 255.0).astype(np.uint8)
        rout[..., 2] = np.clip(dens * peak[2], 0.0, 255.0).astype(np.uint8)
        rout[..., 3] = 255
        push_ring_frames.append(Image.fromarray(rout, "RGBA"))
    add_group(frames, groups, "PushRing", push_ring_frames, 3)

    armor = _fresnel(_size(earth, (56, 56)), power=0.5, floor=0.85)
    armor.alpha_composite(_size(_cell(a, 0, 7), (40, 40)), (8, 8))
    add_group(frames, groups, "SelfEarthArmor", [armor], 5)
    add_group(frames, groups, "SelfIceArmor",
              [_over(_size(_cell(c[0], 2, 4), (56, 56)),
                     _tint(_fresnel(_size(_cell(c[0], 2, 4), (56, 56))),
                           (0.6, 0.95, 1.4)), 0.55)], 3)
    return frames, groups


SHEETS = (
    ("beams", build_beams, r"data\global\ui\magicka\vfx_beams", "vfx_beams.dc6"),
    ("particles", build_particles, r"data\global\ui\magicka\vfx_particles",
     "vfx_particles.dc6"),
    ("world", build_world, r"data\global\ui\magicka\vfx_world", "vfx_world.dc6"),
)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tex-cache", type=Path, default=None,
                        help="directory with extracted texture PNGs")
    parser.add_argument("--preview-dir", type=Path, default=None,
                        help="optional directory for contact-sheet previews")
    parser.add_argument("--xnb-dir", type=Path,
                        default=ROOT / "assets_raw" / "Content" / "EffectTextures")
    parser.add_argument("--out-dir", type=Path,
                        default=ROOT / "assets_d2" / "data" / "global" / "ui" / "magicka")
    parser.add_argument("--header", type=Path,
                        default=ROOT / "src" / "shared" / "vfx_sprites.hpp")
    args = parser.parse_args(argv)

    palette = FastPalette()
    loader = TextureLoader(args.xnb_dir, args.tex_cache)
    args.out_dir.mkdir(parents=True, exist_ok=True)

    headers: dict[str, dict] = {}
    for name, builder, d2_path, filename in SHEETS:
        frames, groups = builder(loader)
        dc6_path = args.out_dir / filename
        dc6_path.write_bytes(build_dc6_frames(frames, palette))
        headers[name] = {
            "path": d2_path,
            "frames": [(img.width, img.height, mode) for img, mode in frames],
            "groups": groups,
        }
        print(f"ok: {dc6_path} frames={len(frames)} groups={len(groups)}")
        if args.preview_dir:
            save_preview_contact(
                dc6_path, Path(args.preview_dir) / f"{name}.png", palette
            )

    emit_vfx_header(args.header, headers)
    print(f"ok: {args.header}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
