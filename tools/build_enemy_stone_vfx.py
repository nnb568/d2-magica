#!/usr/bin/env python3
"""Render Magicka 1 3D perimeter Stone Bastion pieces for armored enemies in Blender.

Produces:
  - assets_d2/data/global/ui/magicka/vfx_enemy_stone.dc6  (24 frames: 4 size tiers x 6 pieces)
  - src/shared/enemy_stone_sprites.hpp

Tiers (matching MonsterVisualMetrics::sizeTier):
  0: Small  (Fallen, Fetish, Quill Rat)
  1: Medium (Skeleton, Zombie, Rogue, Knight)
  2: Large  (Brute, Blunderbore, Megademon, Bloodlord)
  3: XL     (Act Bosses, Gargantuan/Huge)

Pieces per tier:
  0: RimFull         — front-wrapping faceted granite plinth/reef around monster feet
  1: RimChipped      — fractured/chipped plinth for <=50% armor HP
  2: PlateLeft       — heavy angled left-flank granite armor bulwark
  3: PlateRight      — heavy angled right-flank granite armor bulwark
  4: PlateShardLeft  — angular upper-shoulder crest / fractured left remnant
  5: PlateShardRight — angular upper-shoulder crest / fractured right remnant
"""

from __future__ import annotations

import argparse
import math
import os
import random
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS_DIR = ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

FULL_SIZE = 160
ORTHO_SCALE = 3.8
CAM_ANGLE_DEG = 60.0
PIVOT_Z = 0.85

TIER_NAMES = ("Small", "Medium", "Large", "XL")
PIECE_NAMES = (
    "RimFull",
    "RimChipped",
    "PlateLeft",
    "PlateRight",
    "PlateShardLeft",
    "PlateShardRight",
)
TIER_COUNT = len(TIER_NAMES)
PIECE_COUNT = len(PIECE_NAMES)
TOTAL_FRAMES = TIER_COUNT * PIECE_COUNT

EFFECTS_DIR = ROOT / "assets_raw/Content/Models/Effects"
ROCK0_XNB = EFFECTS_DIR / "rock_0.xnb"
ROCK1_XNB = EFFECTS_DIR / "rock01_0.xnb"

DEFAULT_OUT_DIR = ROOT / "assets_d2/data/global/ui/magicka"
DEFAULT_HEADER = ROOT / "src/shared/enemy_stone_sprites.hpp"
CACHE_ROOT = Path(os.environ.get("XDG_CACHE_HOME") or (Path.home() / ".cache")) / "d2-magica"


def _secure_mkdir(path: Path) -> Path:
    missing = []
    current = path
    while not current.exists():
        missing.append(current)
        if current.parent == current:
            break
        current = current.parent
    for directory in reversed(missing):
        directory.mkdir(mode=0o700, exist_ok=True)
        try:
            os.chmod(directory, 0o700)
        except OSError:
            pass
    return path


DEFAULT_WORK_DIR = CACHE_ROOT / "enemy_stone_vfx"


def project_world_to_pixel(wx: float, wy: float, wz: float) -> tuple[float, float]:
    """Match render_wizard_d2.py orthographic camera projection on FULL_SIZE canvas."""
    px_per_unit = FULL_SIZE / ORTHO_SCALE
    ang = math.radians(CAM_ANGLE_DEG)
    px = FULL_SIZE * 0.5 + wx * px_per_unit
    cam_up = wy * math.cos(ang) + (wz - PIVOT_Z) * math.sin(ang)
    py = FULL_SIZE * 0.5 - cam_up * px_per_unit
    return px, py


def _prepare_rock_texture(work_dir: Path) -> Path:
    import numpy as np
    from PIL import Image, ImageFilter
    from export_wizard_model import load_texture

    _secure_mkdir(work_dir)
    r0 = np.asarray(load_texture(ROCK0_XNB).convert("RGBA"), dtype=np.float32)
    r1 = np.asarray(load_texture(ROCK1_XNB).convert("RGBA"), dtype=np.float32)
    # Cool granite base with subtle warm sandstone veining (harmonizes with both
    # Magicka 1 stone armor and D2's colorshift=73 petrified stone monsters).
    rock_blend = np.clip(r1 * 0.72 + r0 * 0.28, 0.0, 255.0).astype(np.uint8)
    rock_blend[..., 3] = 255
    # Mild blur suppresses high-frequency cobble noise so chiseled facets read cleanly at 16-48px.
    img = Image.fromarray(rock_blend, "RGBA").filter(ImageFilter.GaussianBlur(radius=1.2))
    tex_path = work_dir / "rock_blend.png"
    img.save(tex_path)
    return tex_path


# ---------------------------------------------------------------------------
# Stage 2: Blender worker (runs inside `blender -b -P <self> -- --blender-worker`)
# ---------------------------------------------------------------------------

def _run_blender_worker(args: argparse.Namespace) -> int:
    import bmesh
    import bpy
    from mathutils import Euler, Matrix, Vector
    import render_wizard_d2 as rw

    work_dir = Path(args.work_dir)
    renders_dir = work_dir / "renders"
    renders_dir.mkdir(parents=True, exist_ok=True)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene

    class RenderCfg:
        size = FULL_SIZE
        samples = args.samples

    rw.setup_world(scene)
    rw.setup_lights(scene)
    rw.setup_camera(scene)
    rw.setup_render(scene, RenderCfg())
    scene.cycles.max_bounces = 3
    scene.cycles.diffuse_bounces = 2
    scene.cycles.glossy_bounces = 1

    # Crisp directional D2 lighting so both horizontal rims and vertical granite
    # armor plates catch bright sunlit facets against dark D2 dungeons.
    for obj in scene.objects:
        if obj.type == "LIGHT" and obj.name == "KeySun":
            obj.data.energy = 4.6
        elif obj.type == "LIGHT" and obj.name == "FillSun":
            obj.data.energy = 2.0
        elif obj.type == "LIGHT" and obj.name == "RimSun":
            obj.data.energy = 2.1
    rw.add_sun(scene, "FrontBevelSun", 2.2, (74.0, 6.0, -24.0), (1.0, 0.94, 0.84))

    def make_granite_material(name: str, value: float, sat: float, dark_crevice: float):
        mat = bpy.data.materials.new(name)
        nt = mat.node_tree
        nt.nodes.clear()

        out = nt.nodes.new("ShaderNodeOutputMaterial")
        bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
        nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])
        rw._set_input(bsdf, ("Roughness",), 0.74)
        rw._set_input(bsdf, ("Specular IOR Level", "Specular"), 0.32)
        rw._set_input(bsdf, ("Emission Strength",), 0.06)

        tex_coord = nt.nodes.new("ShaderNodeTexCoord")
        mapping = nt.nodes.new("ShaderNodeMapping")
        # Broad stone grain (not fine gravel) so chiseled slabs look monolithic.
        mapping.inputs["Scale"].default_value = (0.55, 0.55, 0.55)
        nt.links.new(tex_coord.outputs["Object"], mapping.inputs["Vector"])

        img_node = nt.nodes.new("ShaderNodeTexImage")
        img = bpy.data.images.load(str(work_dir / "rock_blend.png"), check_existing=True)
        img_node.image = img
        img_node.projection = "BOX"
        img_node.projection_blend = 0.30
        nt.links.new(mapping.outputs["Vector"], img_node.inputs["Vector"])

        hsv = nt.nodes.new("ShaderNodeHueSaturation")
        rw._set_input(hsv, ("Saturation",), sat)
        rw._set_input(hsv, ("Value",), value)
        nt.links.new(img_node.outputs["Color"], hsv.inputs["Color"])

        # Gentle AO grounds seams without turning faces speckled/muddy.
        ao = nt.nodes.new("ShaderNodeAmbientOcclusion")
        ao.samples = 8
        ao.inputs["Distance"].default_value = 0.28
        nt.links.new(hsv.outputs["Color"], ao.inputs["Color"])

        ramp = nt.nodes.new("ShaderNodeValToRGB")
        ramp.color_ramp.elements[0].position = 0.12
        ramp.color_ramp.elements[0].color = (dark_crevice, dark_crevice, dark_crevice, 1.0)
        ramp.color_ramp.elements[1].position = 0.80
        ramp.color_ramp.elements[1].color = (1.0, 1.0, 1.0, 1.0)
        nt.links.new(ao.outputs["AO"], ramp.inputs["Fac"])

        mix = nt.nodes.new("ShaderNodeMix")
        mix.data_type = "RGBA"
        mix.blend_type = "MULTIPLY"
        mix.inputs["Factor"].default_value = 0.55
        nt.links.new(hsv.outputs["Color"], mix.inputs["A"])
        nt.links.new(ramp.outputs["Color"], mix.inputs["B"])

        nt.links.new(mix.outputs["Result"], bsdf.inputs["Base Color"])
        em = bsdf.inputs.get("Emission Color")
        if em is not None:
            nt.links.new(mix.outputs["Result"], em)

        bump = nt.nodes.new("ShaderNodeBump")
        bump.inputs["Strength"].default_value = 0.16
        bump.inputs["Distance"].default_value = 0.025
        nt.links.new(img_node.outputs["Color"], bump.inputs["Height"])
        nt.links.new(bump.outputs["Normal"], bsdf.inputs["Normal"])
        return mat

    # Bright sunlit granite slabs that pop cleanly against dark D2 caves and match RimFull.
    mat_plate = make_granite_material("GranitePlate", value=2.25, sat=0.74, dark_crevice=0.52)
    mat_rim = make_granite_material("GraniteRim", value=1.68, sat=0.72, dark_crevice=0.38)

    def clear_mesh_objects():
        for obj in list(scene.objects):
            if obj.type == "MESH":
                mesh = obj.data
                bpy.data.objects.remove(obj, do_unlink=True)
                if mesh and mesh.users == 0:
                    bpy.data.meshes.remove(mesh)

    def link_bmesh(name: str, bm: "bmesh.types.BMesh", mat) -> "bpy.types.Object":
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        mesh = bpy.data.meshes.new(name)
        bm.to_mesh(mesh)
        bm.free()
        for poly in mesh.polygons:
            poly.use_smooth = False
        obj = bpy.data.objects.new(name, mesh)
        obj.data.materials.append(mat)
        scene.collection.objects.link(obj)
        return obj

    def add_chiseled_rock(
        bm: "bmesh.types.BMesh",
        center: tuple[float, float, float],
        scale: tuple[float, float, float],
        rot_deg: tuple[float, float, float],
        seed: int,
        taper_top: float = 0.55,
        taper_bot: float = 0.92,
        jagged: float = 0.12,
    ):
        """Add a bold, cleanly-faceted granite slab / spire into bm."""
        rng = random.Random(seed)
        sx, sy, sz = scale
        sides = 5 if (seed & 1) == 0 else 6
        rings = [
            (-0.50, taper_bot),
            (0.05,  1.00),
            (0.50,  taper_top),
        ]
        ring_verts = []
        base_phase = rng.uniform(0.0, math.tau)
        for rz, rscale in rings:
            rv = []
            for i in range(sides):
                ang = base_phase + math.tau * (i / sides) + rng.uniform(-0.10, 0.10)
                rad = rscale * (1.0 + rng.uniform(-jagged, jagged))
                vx = math.cos(ang) * 0.5 * sx * rad
                vy = math.sin(ang) * 0.5 * sy * rad
                vz = (rz + rng.uniform(-0.03, 0.03)) * sz
                rv.append(bm.verts.new((vx, vy, vz)))
            ring_verts.append(rv)

        bot_c = bm.verts.new((0.0, 0.0, -0.52 * sz))
        top_c = bm.verts.new((
            rng.uniform(-0.06, 0.06) * sx,
            rng.uniform(-0.06, 0.06) * sy,
            (0.58 + rng.uniform(-0.03, 0.06)) * sz,
        ))
        for r_idx in range(len(ring_verts) - 1):
            r0 = ring_verts[r_idx]
            r1 = ring_verts[r_idx + 1]
            for i in range(sides):
                j = (i + 1) % sides
                bm.faces.new((r0[i], r0[j], r1[j], r1[i]))
        for i in range(sides):
            j = (i + 1) % sides
            bm.faces.new((ring_verts[0][j], ring_verts[0][i], bot_c))
            bm.faces.new((ring_verts[-1][i], ring_verts[-1][j], top_c))

        created = [bot_c, top_c] + [v for ring in ring_verts for v in ring]
        rot_m = Euler(tuple(math.radians(a) for a in rot_deg), "XYZ").to_matrix().to_4x4()
        mat_xform = Matrix.Translation(Vector(center)) @ rot_m
        bmesh.ops.transform(bm, matrix=mat_xform, verts=created)

    def build_rim(tier: int, chipped: bool):
        """Front-wrapping horseshoe reef of bold angular granite spires around (0, 0, 0)."""
        radii = (0.39, 0.56, 0.80, 1.00)
        heights = (0.26, 0.34, 0.44, 0.54)
        widths = (0.19, 0.25, 0.32, 0.38)
        r_base = radii[tier]
        h_base = heights[tier]
        w_base = widths[tier]

        if tier == 0:
            specs = [
                (-160.0, 0.94, 0.96, 1.00),
                (-136.0, 1.00, 1.12, 1.02),
                (-112.0, 0.97, 0.58, 0.92),
                (-90.0,  0.98, 0.44, 0.88),
                (-68.0,  0.97, 0.58, 0.92),
                (-44.0,  1.00, 1.12, 1.02),
                (-20.0,  0.94, 0.96, 1.00),
            ]
            skip_chipped = {1, 3, 5}
        elif tier == 1:
            specs = [
                (-166.0, 0.95, 0.98, 0.96),
                (-146.0, 1.00, 1.18, 1.06),
                (-124.0, 0.98, 0.78, 0.98),
                (-102.0, 0.97, 0.46, 0.90),
                (-78.0,  0.97, 0.46, 0.90),
                (-56.0,  0.98, 0.78, 0.98),
                (-34.0,  1.00, 1.18, 1.06),
                (-14.0,  0.95, 0.98, 0.96),
            ]
            skip_chipped = {1, 4, 6}
        elif tier == 2:
            specs = [
                (-168.0, 0.95, 1.00, 0.96),
                (-150.0, 1.00, 1.22, 1.08),
                (-132.0, 1.00, 0.92, 1.00),
                (-113.0, 0.98, 0.58, 0.94),
                (-94.0,  0.97, 0.44, 0.90),
                (-75.0,  0.98, 0.56, 0.94),
                (-56.0,  0.99, 0.90, 1.00),
                (-35.0,  1.00, 1.22, 1.08),
                (-14.0,  0.95, 1.00, 0.96),
            ]
            skip_chipped = {1, 4, 7}
        else:
            specs = [
                (-170.0, 0.96, 1.02, 0.98),
                (-154.0, 1.00, 1.26, 1.10),
                (-138.0, 1.00, 0.98, 1.04),
                (-121.0, 0.99, 0.68, 0.96),
                (-104.0, 0.98, 0.50, 0.92),
                (-87.0,  0.97, 0.44, 0.90),
                (-70.0,  0.98, 0.56, 0.94),
                (-52.0,  0.99, 0.92, 1.02),
                (-33.0,  1.00, 1.26, 1.10),
                (-12.0,  0.96, 1.02, 0.98),
            ]
            skip_chipped = {1, 4, 6, 8}

        bm = bmesh.new()
        for idx, (ang_deg, r_mul, h_mul, w_mul) in enumerate(specs):
            ang = math.radians(ang_deg)
            cx = math.cos(ang) * r_base * r_mul
            cy = math.sin(ang) * r_base * r_mul
            if chipped and idx in skip_chipped:
                add_chiseled_rock(
                    bm,
                    center=(cx, cy, h_base * 0.12),
                    scale=(w_base * 0.58, w_base * 0.52, h_base * 0.26),
                    rot_deg=(6.0, -8.0, ang_deg + 25.0),
                    seed=900 + tier * 100 + idx,
                    taper_top=0.38,
                    jagged=0.18,
                )
                continue

            eff_h = h_base * h_mul * (0.74 if chipped else 1.0)
            is_flank = abs(ang_deg + 90.0) > 36.0
            outward_tilt = 16.0 if is_flank else 5.0
            tilt_x = math.sin(ang) * outward_tilt
            tilt_y = -math.cos(ang) * outward_tilt
            add_chiseled_rock(
                bm,
                center=(cx, cy, eff_h * 0.42),
                scale=(w_base * w_mul, w_base * 0.78 * w_mul, eff_h),
                rot_deg=(tilt_x, tilt_y, ang_deg + 90.0),
                seed=100 + tier * 100 + idx * 7 + (50 if chipped else 0),
                taper_top=0.38 if is_flank else 0.70,
                taper_bot=1.04,
                jagged=0.13,
            )

        link_bmesh(f"Rim_{tier}_{int(chipped)}", bm, mat_rim)

    def add_sculpted_bastion_plate(
        bm: "bmesh.types.BMesh",
        width: float,
        height: float,
        thickness: float,
        side: int,
        seed: int,
        shard: bool,
    ):
        """Sculpt a clean, bold, heroic faceted Magicka 1 granite armor plate.

        Uses broad planar chiseled facets (kite-shield / stone-pauldron geometry)
        so it reads unmistakably as solid carved stone armor at 14-48px scale.
        side = -1 for Left flank, +1 for Right flank. Centered at (0, 0, PIVOT_Z).
        """
        rng = random.Random(seed)
        if not shard:
            # Clean heroic curved polygonal shield-bulwark:
            # (z_norm, half_w_mul, front_ridge_mul, curve_back_mul)
            rows = [
                (-0.48, 0.20, 0.42, 0.04),  # sharp lower point
                (-0.18, 0.76, 0.92, 0.14),  # lower armored flank
                (0.14,  1.00, 1.08, 0.20),  # broad upper-mid shield crest
                (0.42,  0.72, 0.76, 0.14),  # beveled upper shoulder ridge
            ]
        else:
            # Aggressive angular granite pauldron / shoulder horn-crest
            rows = [
                (-0.42, 0.26, 0.45, 0.04),
                (-0.04, 0.92, 1.00, 0.16),
                (0.32,  0.76, 0.85, 0.14),
            ]

        ring_verts = []
        for zn, wm, rb, curve in rows:
            hw = 0.5 * width * wm
            t_front = 0.5 * thickness * (0.65 + 0.65 * rb)
            t_back = -0.42 * thickness
            z = zn * height
            j = lambda mag: rng.uniform(-mag, mag)
            # 6-point hexagonal chiseled cross-section with strong front central spine:
            pts = [
                (-hw,            t_back + curve * width,             z + j(0.012) * height),
                (-hw * 0.54,     -t_front * 0.76,                    z + j(0.012) * height),
                (j(0.02) * width, -t_front * 1.24,                   z + j(0.012) * height),
                (hw * 0.54,      -t_front * 0.76,                    z + j(0.012) * height),
                (hw,             t_back + curve * width,             z + j(0.012) * height),
                (0.0,            t_back - 0.18 * thickness,          z + j(0.012) * height),
            ]
            ring_verts.append([bm.verts.new(p) for p in pts])

        n_pts = 6
        bot_v = bm.verts.new((0.0, -0.08 * thickness, -0.56 * height))
        # Subtle outward-swept top granite crest peak
        top_v = bm.verts.new((
            side * (0.14 if not shard else 0.24) * width,
            -0.06 * thickness,
            (0.56 if not shard else 0.54) * height,
        ))

        for r_i in range(len(ring_verts) - 1):
            r0 = ring_verts[r_i]
            r1 = ring_verts[r_i + 1]
            for k in range(n_pts):
                kn = (k + 1) % n_pts
                bm.faces.new((r0[k], r0[kn], r1[kn], r1[k]))
        for k in range(n_pts):
            kn = (k + 1) % n_pts
            bm.faces.new((ring_verts[0][kn], ring_verts[0][k], bot_v))
            bm.faces.new((ring_verts[-1][k], ring_verts[-1][kn], top_v))

        # Single bold diagonal granite shoulder-lip / overlapping armor plate ridge
        if not shard:
            add_chiseled_rock(
                bm,
                center=(side * width * 0.22, -thickness * 0.20, height * 0.26),
                scale=(width * 0.64, thickness * 1.05, height * 0.34),
                rot_deg=(-12.0, side * 24.0, side * -12.0),
                seed=seed + 19,
                taper_top=0.45,
                taper_bot=0.95,
                jagged=0.08,
            )
        else:
            # Outward-swept granite pauldron horn
            add_chiseled_rock(
                bm,
                center=(side * width * 0.24, -thickness * 0.16, height * 0.20),
                scale=(width * 0.54, thickness * 0.90, height * 0.44),
                rot_deg=(-10.0, side * 34.0, side * -14.0),
                seed=seed + 41,
                taper_top=0.30,
                taper_bot=0.92,
                jagged=0.09,
            )

        # Wrap around monster's left (-1) or right (+1) flank cleanly, tilting the
        # carved front bevel slightly skyward so overhead D2 light catches the facets.
        yaw_deg = side * (30.0 if not shard else 26.0)
        lean_y_deg = -side * (10.0 if not shard else 22.0)
        lean_x_deg = -16.0 if not shard else -20.0
        rot_m = Euler(
            (math.radians(lean_x_deg), math.radians(lean_y_deg), math.radians(yaw_deg)),
            "XYZ",
        ).to_matrix().to_4x4()
        xform = Matrix.Translation(Vector((0.0, 0.0, PIVOT_Z))) @ rot_m
        bmesh.ops.transform(bm, matrix=xform, verts=bm.verts)

    def build_plate(tier: int, side: int, shard: bool):
        # Clean, proportional D2 sprite dimensions across all 4 tiers:
        # Full plates: S ~14x24px, M ~18x33px, L ~24x42px, XL ~28x50px.
        # Shards/Pauldrons: S ~12x16px, M ~16x22px, L ~20x28px, XL ~24x33px.
        if not shard:
            dims = (
                (0.31, 0.58, 0.20),
                (0.40, 0.78, 0.25),
                (0.51, 1.00, 0.30),
                (0.60, 1.18, 0.35),
            )
        else:
            dims = (
                (0.26, 0.40, 0.18),
                (0.34, 0.54, 0.22),
                (0.44, 0.68, 0.26),
                (0.52, 0.80, 0.30),
            )
        w, h, t = dims[tier]
        bm = bmesh.new()
        seed = 2000 + tier * 100 + (0 if side < 0 else 37) + (500 if shard else 0)
        add_sculpted_bastion_plate(bm, w, h, t, side=side, seed=seed, shard=shard)
        link_bmesh(f"Plate_{tier}_{side}_{int(shard)}", bm, mat_plate)

    jobs = []
    for tier in range(TIER_COUNT):
        for piece in range(PIECE_COUNT):
            if args.test_smoke and not (tier == 1 and piece in (0, 2)):
                continue
            jobs.append((tier, piece))

    t0 = time.time()
    for tier, piece in jobs:
        clear_mesh_objects()
        if piece == 0:
            build_rim(tier, chipped=False)
        elif piece == 1:
            build_rim(tier, chipped=True)
        elif piece == 2:
            build_plate(tier, side=-1, shard=False)
        elif piece == 3:
            build_plate(tier, side=+1, shard=False)
        elif piece == 4:
            build_plate(tier, side=-1, shard=True)
        elif piece == 5:
            build_plate(tier, side=+1, shard=True)

        frame_idx = tier * PIECE_COUNT + piece
        scene.render.filepath = str(renders_dir / f"f_{frame_idx:04d}.png")
        bpy.ops.render.render(write_still=True)

    elapsed = time.time() - t0
    print(f"Blender rendered {len(jobs)} frames in {elapsed:.1f}s")
    return 0


# ---------------------------------------------------------------------------
# Stage 3: Tight auto-crop + DC6 pack + C++ header + optional preview grid
# ---------------------------------------------------------------------------

def _crop_and_measure(img, anchor_px: tuple[float, float], pad: int = 1):
    import numpy as np
    from PIL import Image

    arr = np.asarray(img.convert("RGBA"))
    mask = arr[..., 3] >= 90
    if not mask.any():
        return Image.new("RGBA", (8, 8), (0, 0, 0, 0)), 4, 4

    ys, xs = np.nonzero(mask)
    x0 = max(0, int(xs.min()) - pad)
    y0 = max(0, int(ys.min()) - pad)
    x1 = min(arr.shape[1], int(xs.max()) + 1 + pad)
    y1 = min(arr.shape[0], int(ys.max()) + 1 + pad)
    cropped = img.crop((x0, y0, x1, y1))
    piv_x = int(round(anchor_px[0] - x0))
    piv_y = int(round(anchor_px[1] - y0))
    return cropped, piv_x, piv_y


def _pack_dc6_and_header(
    work_dir: Path,
    out_dir: Path,
    header_path: Path,
    smoke: bool,
    preview_path: Path | None,
) -> None:
    from PIL import Image
    import vfx_dc6_lib

    renders_dir = work_dir / "renders"
    palette = vfx_dc6_lib.FastPalette(vfx_dc6_lib.DEFAULT_PALETTE)
    out_dir.mkdir(parents=True, exist_ok=True)

    rim_anchor = project_world_to_pixel(0.0, 0.0, 0.0)
    plate_anchor = project_world_to_pixel(0.0, 0.0, PIVOT_Z)

    smoke_rim = renders_dir / f"f_{1 * PIECE_COUNT + 0:04d}.png"
    smoke_plate = renders_dir / f"f_{1 * PIECE_COUNT + 2:04d}.png"

    frames_for_dc6: list[tuple[Image.Image, int]] = []
    metrics: list[list[tuple[int, int, int, int, int]]] = []

    for tier in range(TIER_COUNT):
        tier_metrics = []
        for piece in range(PIECE_COUNT):
            fidx = tier * PIECE_COUNT + piece
            src = renders_dir / f"f_{fidx:04d}.png"
            if not src.is_file():
                if smoke:
                    src = smoke_rim if piece in (0, 1) else smoke_plate
                else:
                    raise FileNotFoundError(f"Missing rendered frame: {src}")
            im = Image.open(src).convert("RGBA")
            anchor = rim_anchor if piece in (0, 1) else plate_anchor
            cropped, piv_x, piv_y = _crop_and_measure(im, anchor, pad=1)
            frames_for_dc6.append((cropped, 5))
            tier_metrics.append((fidx, cropped.width, cropped.height, piv_x, piv_y))
        metrics.append(tier_metrics)

    dc6_bytes = vfx_dc6_lib.build_dc6_frames(frames_for_dc6, palette)
    dc6_path = out_dir / "vfx_enemy_stone.dc6"
    dc6_path.write_bytes(dc6_bytes)
    print(f"Packed {dc6_path}: {len(dc6_bytes)} bytes, {len(frames_for_dc6)} frames")
    for tier in range(TIER_COUNT):
        summary = ", ".join(
            f"{PIECE_NAMES[p]}={w}x{h}@({px},{py})"
            for p, (_, w, h, px, py) in enumerate(metrics[tier])
        )
        print(f"  Tier {TIER_NAMES[tier]}: {summary}")

    lines = [
        "#pragma once",
        "",
        "// Auto-generated by tools/build_enemy_stone_vfx.py — DO NOT EDIT.",
        "// Blender-rendered Magicka 1 3D perimeter Stone Bastion pieces for armored enemies.",
        "",
        "#include <cstdint>",
        "",
        "namespace magicka::enemy_stone_sprites {",
        "",
        'constexpr char kEnemyStonePath[] = "data\\\\global\\\\ui\\\\magicka\\\\vfx_enemy_stone";',
        "",
        f"constexpr int kTierCount  = {TIER_COUNT};",
        "constexpr int kTierSmall  = 0;",
        "constexpr int kTierMedium = 1;",
        "constexpr int kTierLarge  = 2;",
        "constexpr int kTierXL     = 3;",
        "",
        "constexpr int kPieceRimFull         = 0;",
        "constexpr int kPieceRimChipped      = 1;",
        "constexpr int kPiecePlateLeft       = 2;",
        "constexpr int kPiecePlateRight      = 3;",
        "constexpr int kPiecePlateShardLeft  = 4;",
        "constexpr int kPiecePlateShardRight = 5;",
        f"constexpr int kPieceCount           = {PIECE_COUNT};",
        f"constexpr int kTotalFrames          = {TOTAL_FRAMES};",
        "",
        "struct PieceMetrics {",
        "    std::int32_t frame;",
        "    std::int32_t width;",
        "    std::int32_t height;",
        "    std::int32_t pivotX;",
        "    std::int32_t pivotY;",
        "};",
        "",
        "constexpr PieceMetrics kPieces[kTierCount][kPieceCount] = {",
    ]
    for tier in range(TIER_COUNT):
        lines.append(f"    {{ // {TIER_NAMES[tier]}")
        for piece in range(PIECE_COUNT):
            fidx, w, h, px, py = metrics[tier][piece]
            lines.append(
                f"        {{{fidx}, {w}, {h}, {px}, {py}}}, // {PIECE_NAMES[piece]}"
            )
        lines.append("    },")
    lines.extend([
        "};",
        "",
        "}  // namespace magicka::enemy_stone_sprites",
        "",
    ])
    header_path.parent.mkdir(parents=True, exist_ok=True)
    header_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {header_path}")

    if preview_path is not None:
        _render_preview_sheet(dc6_bytes, metrics, palette, preview_path)


def _render_preview_sheet(dc6_bytes: bytes, metrics, palette, preview_path: Path) -> None:
    """Decode actual packed DC6 frames and composite on S/M/L/XL monster silhouettes."""
    from PIL import Image, ImageDraw
    import dc6_verify

    _, _, _, _, dirs, fpd = dc6_verify.read_header(dc6_bytes)
    ptrs = dc6_verify.read_pointers(dc6_bytes, dirs * fpd)
    verify_pal = dc6_verify.Palette(palette.path)
    decoded = [
        dc6_verify.decode_frame(dc6_bytes, ptr, verify_pal)[0].convert("RGBA")
        for ptr in ptrs
    ]

    monsters = [
        ("Small (Fallen)",    0, 16, 26, 48, 22, 46),
        ("Medium (Skeleton)", 1, 22, 35, 66, 28, 66),
        ("Large (Brute)",     2, 34, 46, 85, 48, 86),
        ("XL (Diablo/Boss)",  3, 42, 54, 96, 62, 102),
    ]
    hp_levels = [1.00, 0.50, 0.20]

    cell_w, cell_h = 186, 178
    canvas = Image.new("RGBA", (cell_w * len(hp_levels), cell_h * len(monsters)), (24, 21, 18, 255))
    draw = ImageDraw.Draw(canvas)

    def blit_piece(tier: int, piece: int, ax: int, ay: int):
        fidx, w, h, px, py = metrics[tier][piece]
        canvas.alpha_composite(decoded[fidx], (ax - px, ay - py))

    for row, (label, size_tier, rx, torso_y, head_y, sw, sh) in enumerate(monsters):
        for col, hp in enumerate(hp_levels):
            ox = col * cell_w
            oy = row * cell_h
            draw.rectangle([ox + 2, oy + 2, ox + cell_w - 3, oy + cell_h - 3],
                           fill=(32, 28, 24, 255), outline=(65, 58, 50, 255))
            feet_x = ox + cell_w // 2
            feet_y = oy + cell_h - 28

            draw.ellipse(
                [feet_x - rx - 4, feet_y - rx // 2, feet_x + rx + 4, feet_y + rx // 2],
                fill=(18, 16, 14, 200),
            )

            # Petrified stone-tinted monster silhouette (matching colorshift=73 look!)
            leg_w = max(4, sw // 5)
            draw.rectangle([feet_x - sw // 4 - leg_w // 2, feet_y - sh // 3,
                            feet_x - sw // 4 + leg_w // 2, feet_y], fill=(120, 120, 120, 255))
            draw.rectangle([feet_x + sw // 4 - leg_w // 2, feet_y - sh // 3,
                            feet_x + sw // 4 + leg_w // 2, feet_y], fill=(112, 112, 112, 255))
            draw.ellipse([feet_x - sw // 2, feet_y - int(sh * 0.78),
                          feet_x + sw // 2, feet_y - sh // 4],
                         fill=(144, 144, 144, 255), outline=(88, 88, 88, 255))
            head_r = max(7, sw // 4)
            draw.ellipse([feet_x - head_r, feet_y - sh,
                          feet_x + head_r, feet_y - sh + head_r * 2],
                         fill=(172, 172, 172, 255), outline=(92, 92, 92, 255))

            # Compose Variant 2 Stone Bastion pieces (exact same rules as C++ renderer!)
            rim_piece = 0 if hp > 0.50 else 1
            blit_piece(size_tier, rim_piece, feet_x, feet_y + (2 if size_tier >= 2 else 1))

            if size_tier >= 2:
                # Large & XL: 2 heavy lower flank plates + 2 distinct upper granite pauldrons
                flank_y = feet_y - int(round(torso_y * 0.86))
                shoulder_rx = int(round(rx * 0.78))
                shoulder_y = feet_y - int(round(head_y * 0.84))
                shoulder_tier = size_tier - 1
                if hp > 0.60:
                    blit_piece(size_tier, 2, feet_x - rx, flank_y)
                    blit_piece(size_tier, 3, feet_x + rx, flank_y)
                    blit_piece(shoulder_tier, 4, feet_x - shoulder_rx, shoulder_y)
                    blit_piece(shoulder_tier, 5, feet_x + shoulder_rx, shoulder_y)
                elif hp > 0.38:
                    blit_piece(size_tier, 2, feet_x - rx, flank_y)
                    blit_piece(size_tier, 3, feet_x + rx, flank_y)
                elif hp > 0.24:
                    blit_piece(size_tier, 2, feet_x - rx, flank_y)
                    blit_piece(size_tier, 5, feet_x + rx, flank_y + 2)
                else:
                    blit_piece(size_tier, 4, feet_x - rx + 2, flank_y + 2)
            else:
                plate_y = feet_y - torso_y
                if hp > 0.60:
                    blit_piece(size_tier, 2, feet_x - rx, plate_y)
                    blit_piece(size_tier, 3, feet_x + rx, plate_y)
                elif hp > 0.30:
                    blit_piece(size_tier, 2, feet_x - rx, plate_y)
                    blit_piece(size_tier, 5, feet_x + rx, plate_y + 2)
                else:
                    blit_piece(size_tier, 4, feet_x - rx + 1, plate_y + 2)

            bar_y = feet_y - head_y - 8
            draw.rectangle([feet_x - 14, bar_y - 1, feet_x + 14, bar_y + 4], fill=(0, 0, 0, 255))
            draw.rectangle([feet_x - 13, bar_y, feet_x + 13, bar_y + 3], fill=(45, 38, 30, 255))
            fill_w = int(round(26 * hp))
            if fill_w > 0:
                draw.rectangle([feet_x - 13, bar_y, feet_x - 13 + fill_w, bar_y + 3],
                               fill=(195, 165, 115, 255))

            draw.text((ox + 8, oy + 6), f"{label}  HP={int(hp * 100)}%", fill=(225, 215, 195, 255))

    preview_path.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(preview_path)
    print(f"Wrote preview composite -> {preview_path}")


def _parse_args() -> argparse.Namespace:
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--blender-worker", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR)
    p.add_argument("--header", type=Path, default=DEFAULT_HEADER)
    p.add_argument("--work-dir", type=Path, default=DEFAULT_WORK_DIR)
    p.add_argument("--samples", type=int, default=16)
    p.add_argument("--test-smoke", action="store_true")
    p.add_argument("--preview", type=Path, default=None)
    return p.parse_args(argv)


def main() -> int:
    args = _parse_args()
    if args.blender_worker:
        return _run_blender_worker(args)

    _prepare_rock_texture(args.work_dir)
    cmd = [
        "blender", "--background", "--python-exit-code", "1",
        "-P", str(Path(__file__).resolve()),
        "--", "--blender-worker",
        "--work-dir", str(args.work_dir),
        "--samples", str(args.samples),
    ]
    if args.test_smoke:
        cmd.append("--test-smoke")
    subprocess.run(cmd, check=True)

    _pack_dc6_and_header(
        work_dir=args.work_dir,
        out_dir=args.out_dir,
        header_path=args.header,
        smoke=args.test_smoke,
        preview_path=args.preview,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
