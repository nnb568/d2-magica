#!/usr/bin/env python3
"""Render Magicka 1 3D armors and frozen ice crystal in Blender and pack D2 DC6 atlases.

Produces:
  - assets_d2/data/global/ui/magicka/vfx_armor_stone.dc6  (544 frames: 16 dirs x 34 pose frames)
  - assets_d2/data/global/ui/magicka/vfx_armor_ice.dc6    (544 frames: 16 dirs x 34 pose frames)
  - assets_d2/data/global/ui/magicka/vfx_armor_both.dc6   (544 frames: 16 dirs x 34 pose frames)
  - assets_d2/data/global/ui/magicka/vfx_frozen.dc6       (16 frames: 4 player frozen, 4 monster frozen, 8 elite stone)
  - src/shared/armor_sprites.hpp

Uses Magicka 1's original skinned `combined_armor.xnb` (same 28-bone skeleton as the wizard)
with the wizard mesh set as a Cycles Holdout matte so back-facing armor plates/spikes are
physically occluded and shadows fall onto the armor while the live Sorceress DCC shows through.
Also renders Magicka 1's original faceted 3D `ice.xnb` crystal shell for `StatusEffects::Frozen`.
"""

from __future__ import annotations

import argparse
import io
import math
import os
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS_DIR = ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

# Canvas geometry: tight border crop of the 160x160 render_wizard_d2 camera.
# Full render pivot (0, 0, 0) is at (80, 111) in top-down PNG coordinates.
# Border x=[32..128] (96 px), blender y=[28..140] -> PNG y=[20..132] (112 px).
FULL_SIZE = 160
BORDER_X0 = 32
BORDER_X1 = 128
BORDER_Y_BLENDER_0 = 28
BORDER_Y_BLENDER_1 = 140
CANVAS_W = BORDER_X1 - BORDER_X0                     # 96
CANVAS_H = BORDER_Y_BLENDER_1 - BORDER_Y_BLENDER_0   # 112
PIVOT_X = 80 - BORDER_X0                             # 48
PIVOT_Y = 111 - (FULL_SIZE - BORDER_Y_BLENDER_1)     # 91

NUM_DIRS = 16

# (mode_name, clip_name, out_frames, clip_denom, step)
# Frame i samples fraction (i * step) / clip_denom of the animation clip.
ARMOR_MODES = [
    ("TN", "idle",            4, 8,  2),
    ("NU", "idle_agg",        4, 8,  2),
    ("WL", "move_walk",       8, 8,  1),
    ("RN", "move_run",        8, 8,  1),
    ("SC", "cast_force_push", 6, 11, 2),
    ("GH", "hit_slide",       4, 7,  2),
]
FRAMES_PER_DIR = sum(m[2] for m in ARMOR_MODES)       # 34
TOTAL_ARMOR_FRAMES = NUM_DIRS * FRAMES_PER_DIR        # 544

PLAYER_FROZEN_COUNT = 4
MONSTER_FROZEN_COUNT = 4
ELITE_STONE_COUNT = 8
TOTAL_FROZEN_FRAMES = PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT + ELITE_STONE_COUNT  # 16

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


WIZARD_GLB_DEFAULT = CACHE_ROOT / "wizard_model" / "wizard.glb"
EFFECTS_DIR = ROOT / "assets_raw/Content/Models/Effects"
COMBINED_ARMOR_XNB = EFFECTS_DIR / "combined_armor.xnb"
FROZEN_ICE_XNB = EFFECTS_DIR / "ice.xnb"
ROCK0_XNB = EFFECTS_DIR / "rock_0.xnb"
ROCK1_XNB = EFFECTS_DIR / "rock01_0.xnb"
ICE0_XNB = EFFECTS_DIR / "ice_barrier00_0.xnb"
ICE1_XNB = EFFECTS_DIR / "ice_barrier01_0.xnb"

DEFAULT_OUT_DIR = ROOT / "assets_d2/data/global/ui/magicka"
DEFAULT_HEADER = ROOT / "src/shared/armor_sprites.hpp"


# ---------------------------------------------------------------------------
# Stage 1: XNB -> GLB export (pure Python, no bpy)
# ---------------------------------------------------------------------------

def _export_assets(work_dir: Path, wizard_glb: Path) -> tuple[Path, Path, Path, Path]:
    import numpy as np
    from PIL import Image
    from export_wizard_model import (
        ContentParser,
        DEFAULT_ANIM,
        GlbBuilder,
        Model,
        ModelPart,
        _accessor_min_max,
        _f32s,
        _normalize,
        _normalize_quat,
        _pick_clips,
        _quat_sign_fix,
        _rename_clips,
        decompress_xnb_lzx,
        load_content,
        load_texture,
    )

    _secure_mkdir(work_dir)

    if not wizard_glb.is_file():
        _secure_mkdir(wizard_glb.parent)
        print(f"Exporting wizard GLB -> {wizard_glb.parent}")
        subprocess.run(
            [sys.executable, str(TOOLS_DIR / "export_wizard_model.py"),
             "--out-dir", str(wizard_glb.parent)],
            check=True,
        )

    # Blend rock01_0 (cool granite) + rock_0 (warm earth) for iconic Magicka 1 stone armor.
    r0 = np.asarray(load_texture(ROCK0_XNB).convert("RGBA"), dtype=np.float32)
    r1 = np.asarray(load_texture(ROCK1_XNB).convert("RGBA"), dtype=np.float32)
    rock_blend = np.clip(r1 * 0.62 + r0 * 0.38, 0.0, 255.0).astype(np.uint8)
    rock_blend[..., 3] = 255
    rock_tex_path = work_dir / "rock_blend.png"
    Image.fromarray(rock_blend, "RGBA").save(rock_tex_path)

    # Blend ice_barrier00_0 (deep glacial cyan) + ice_barrier01_0 (frosted specular facets).
    i0 = np.asarray(load_texture(ICE0_XNB).convert("RGBA"), dtype=np.float32)
    i1 = np.asarray(load_texture(ICE1_XNB).convert("RGBA"), dtype=np.float32)
    ice_blend = np.clip(i0 * 0.80 + i1 * 0.45, 0.0, 255.0).astype(np.uint8)
    ice_blend[..., 3] = 255
    ice_tex_path = work_dir / "ice_blend.png"
    Image.fromarray(ice_blend, "RGBA").save(ice_tex_path)

    class FlexParser(ContentParser):
        def _model(self):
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
                self.read_obj()
            for _ in range(self.r.u32()):
                part = ModelPart()
                part.name = self.read_obj()
                bone_ref()
                _f32s(self.r, 4)
                vbuf = self.read_obj()
                ibuf = self.read_obj()
                self.read_obj()
                subparts = []
                for _ in range(self.r.u32()):
                    sp = struct.unpack("<6I", self.r.take(24))
                    self.read_obj()
                    eff = self.r.varint()
                    subparts.append((sp, eff))
                    model.effects.append(eff)
                part.vertices = vbuf
                part.indices = (ibuf, subparts)
                model.parts.append(part)
            model.root_bone = bone_ref()
            self.read_obj()
            return model

        def _vertex_buffer(self):
            return self.r.take(self.r.u32())

        def read_obj(self):
            pos = self.r.pos
            idx = self.r.varint()
            if idx == 0:
                return None
            if "RenderDeferredEffect" in self.readers[idx - 1][0]:
                return "deferred_effect"
            self.r.pos = pos
            return super().read_obj()

    def parse_xnb(path: Path) -> FlexParser:
        raw = path.read_bytes()
        fsize = struct.unpack_from("<I", raw, 6)[0]
        payload = decompress_xnb_lzx(raw[10:fsize]) if (raw[5] & 0x80) else raw[10:fsize]
        return FlexParser(payload, raw[4])

    def png_bytes(path: Path) -> bytes:
        return path.read_bytes()

    # --- Export combined_armor.glb (28-bone wizard skeleton, 2 meshes: stone_armor & ice_armor) ---
    cp = parse_xnb(COMBINED_ARMOR_XNB)
    model = cp.root["model"]
    shared_bones = cp.root["shared_bones"]
    bones = [cp.shared[i - 1] for i in shared_bones]
    for idx, b in enumerate(bones):
        b.index = idx
        b.parent = shared_bones.index(b.parent) if b.parent in shared_bones else -1

    anim_cp = load_content(DEFAULT_ANIM)
    clips = _rename_clips(_pick_clips(anim_cp.shared, anim_cp.root["clips"]))

    pt = model.parts[0]
    vbuf = pt.vertices
    ibuf, subparts = pt.indices
    stride = 52
    n_verts = len(vbuf) // stride

    positions, normals, uvs, joints, weights = [], [], [], [], []
    for i in range(n_verts):
        off = i * stride
        pos = struct.unpack_from("<3f", vbuf, off)
        bi = struct.unpack_from("<4B", vbuf, off + 12)
        bw = struct.unpack_from("<4f", vbuf, off + 16)
        nrm = struct.unpack_from("<3f", vbuf, off + 32)
        uv = struct.unpack_from("<2f", vbuf, off + 44)
        tot = sum(bw)
        if tot > 1e-6:
            bw = tuple(w / tot for w in bw)
        else:
            bw = (1.0, 0.0, 0.0, 0.0)
            bi = (0, 0, 0, 0)
        positions.append(pos)
        normals.append(_normalize(nrm))
        uvs.append(uv)
        joints.append(bi)
        weights.append(bw)

    glb = GlbBuilder()
    pmin, pmax = _accessor_min_max(positions)
    pos_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{n_verts * 3}f", *[c for p in positions for c in p]),
                     GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, n_verts, "VEC3", pmin, pmax,
    )
    nrm_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{n_verts * 3}f", *[c for n in normals for c in n]),
                     GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, n_verts, "VEC3",
    )
    uv_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{n_verts * 2}f", *[c for u in uvs for c in u]),
                     GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, n_verts, "VEC2",
    )
    jnt_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{n_verts * 4}B", *[c for j in joints for c in j]),
                     GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.UBYTE, n_verts, "VEC4",
    )
    wgt_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{n_verts * 4}f", *[c for w in weights for c in w]),
                     GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, n_verts, "VEC4",
    )
    ibm = [v for b in bones for v in b.inverse_bind]
    ibm_acc = glb.add_accessor(
        glb.add_view(struct.pack(f"<{len(ibm)}f", *ibm)),
        GlbBuilder.FLOAT, len(bones), "MAT4",
    )

    v_rock = glb.add_view(png_bytes(rock_tex_path))
    v_ice = glb.add_view(png_bytes(ice_tex_path))
    glb.doc["images"] = [
        {"bufferView": v_rock, "mimeType": "image/png"},
        {"bufferView": v_ice, "mimeType": "image/png"},
    ]
    glb.doc["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]
    glb.doc["textures"] = [{"sampler": 0, "source": 0}, {"sampler": 0, "source": 1}]
    glb.doc["materials"] = [
        {"name": "stone_armor_mat", "doubleSided": True,
         "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                  "metallicFactor": 0.0, "roughnessFactor": 0.80}},
        {"name": "ice_armor_mat", "doubleSided": True,
         "pbrMetallicRoughness": {"baseColorTexture": {"index": 1},
                                  "metallicFactor": 0.05, "roughnessFactor": 0.15}},
    ]

    mesh_names = ["stone_armor", "ice_armor"]
    meshes = []
    for si, (sp, _eff) in enumerate(subparts):
        base_v, start_i, prim_c = sp[1], sp[3], sp[4]
        sub_idx = []
        for t in range(prim_c):
            a = ibuf[start_i + t * 3] + base_v
            b = ibuf[start_i + t * 3 + 1] + base_v
            c = ibuf[start_i + t * 3 + 2] + base_v
            pa, pb, pc = positions[a], positions[b], positions[c]
            e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
            e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
            fn = (e1[1] * e2[2] - e1[2] * e2[1],
                  e1[2] * e2[0] - e1[0] * e2[2],
                  e1[0] * e2[1] - e1[1] * e2[0])
            rn = tuple(normals[a][k] + normals[b][k] + normals[c][k] for k in range(3))
            if fn[0] * rn[0] + fn[1] * rn[1] + fn[2] * rn[2] < 0.0:
                b, c = c, b
            sub_idx.extend((a, b, c))
        idx_acc = glb.add_accessor(
            glb.add_view(struct.pack(f"<{len(sub_idx)}H", *sub_idx),
                         GlbBuilder.ELEMENT_ARRAY_BUFFER),
            GlbBuilder.USHORT, len(sub_idx), "SCALAR",
        )
        meshes.append({
            "name": mesh_names[si],
            "primitives": [{
                "attributes": {
                    "POSITION": pos_acc, "NORMAL": nrm_acc, "TEXCOORD_0": uv_acc,
                    "JOINTS_0": jnt_acc, "WEIGHTS_0": wgt_acc,
                },
                "indices": idx_acc, "material": si, "mode": 4,
            }],
        })
    glb.doc["meshes"] = meshes

    nodes = glb.doc["nodes"]
    bone_nodes = []
    for b in bones:
        nodes.append({
            "name": b.name,
            "translation": list(b.translation),
            "rotation": list(_normalize_quat(b.rotation)),
            "scale": list(b.scale),
        })
        bone_nodes.append(len(nodes) - 1)
    roots = []
    for b in bones:
        if 0 <= b.parent < len(bone_nodes):
            nodes[bone_nodes[b.parent]].setdefault("children", []).append(bone_nodes[b.index])
        else:
            roots.append(bone_nodes[b.index])
    for mi, nm in enumerate(mesh_names):
        nodes.append({"name": nm, "mesh": mi, "skin": 0})
        roots.append(len(nodes) - 1)
    glb.doc["scenes"][0]["nodes"] = roots
    glb.doc["skins"] = [{
        "name": "armor_skin", "joints": bone_nodes,
        "inverseBindMatrices": ibm_acc, "skeleton": bone_nodes[0],
    }]

    bone_lookup = {}
    for b in bones:
        bone_lookup.setdefault(b.name, bone_nodes[b.index])
        bone_lookup.setdefault(b.name.lower(), bone_nodes[b.index])

    wanted_clips = {m[1] for m in ARMOR_MODES}
    animations = []
    for clip in clips:
        if clip.name not in wanted_clips:
            continue
        samplers, channels = [], []
        for bname, keys in clip.channels:
            node = bone_lookup.get(bname) or bone_lookup.get(bname.lower())
            if node is None or not keys:
                continue
            times = [k[0] for k in keys]
            t_acc = glb.add_accessor(
                glb.add_view(struct.pack(f"<{len(times)}f", *times)),
                GlbBuilder.FLOAT, len(times), "SCALAR", [min(times)], [max(times)],
            )
            tr, ro, sc = [], [], []
            prev = None
            for _, t, r, s in keys:
                q = _normalize_quat(r)
                if prev is not None:
                    q = _quat_sign_fix(q, prev)
                prev = q
                tr.extend(t)
                ro.extend(q)
                sc.extend(s)
            for path_nm, arr, typ in (("translation", tr, "VEC3"),
                                      ("rotation", ro, "VEC4"),
                                      ("scale", sc, "VEC3")):
                o_acc = glb.add_accessor(
                    glb.add_view(struct.pack(f"<{len(arr)}f", *arr)),
                    GlbBuilder.FLOAT, len(times), typ,
                )
                si = len(samplers)
                samplers.append({"input": t_acc, "output": o_acc, "interpolation": "LINEAR"})
                channels.append({"sampler": si, "target": {"node": node, "path": path_nm}})
        if channels:
            animations.append({"name": clip.name, "samplers": samplers, "channels": channels})
    glb.doc["animations"] = animations

    armor_glb = work_dir / "combined_armor.glb"
    armor_glb.write_bytes(glb.to_glb())

    # --- Export frozen_ice.glb (Magicka 1 ice.xnb faceted 3D crystal shell) ---
    fcp = parse_xnb(FROZEN_ICE_XNB)
    fmodel = fcp.root
    fpt = fmodel.parts[0]
    fvbuf = fpt.vertices
    fibuf, fsub = fpt.indices
    fstride = 32
    fn_verts = len(fvbuf) // fstride
    fpos, fnrm, fuv = [], [], []
    for i in range(fn_verts):
        off = i * fstride
        fpos.append(struct.unpack_from("<3f", fvbuf, off))
        fnrm.append(_normalize(struct.unpack_from("<3f", fvbuf, off + 12)))
        fuv.append(struct.unpack_from("<2f", fvbuf, off + 24))
    fsp = fsub[0][0]
    fbase_v, fstart_i, fprim_c = fsp[1], fsp[3], fsp[4]
    fidx = []
    for t in range(fprim_c):
        a = fibuf[fstart_i + t * 3] + fbase_v
        b = fibuf[fstart_i + t * 3 + 1] + fbase_v
        c = fibuf[fstart_i + t * 3 + 2] + fbase_v
        pa, pb, pc = fpos[a], fpos[b], fpos[c]
        e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2])
        e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
        fn = (e1[1] * e2[2] - e1[2] * e2[1],
              e1[2] * e2[0] - e1[0] * e2[2],
              e1[0] * e2[1] - e1[1] * e2[0])
        rn = tuple(fnrm[a][k] + fnrm[b][k] + fnrm[c][k] for k in range(3))
        if fn[0] * rn[0] + fn[1] * rn[1] + fn[2] * rn[2] < 0.0:
            b, c = c, b
        fidx.extend((a, b, c))

    fglb = GlbBuilder()
    fpmin, fpmax = _accessor_min_max(fpos)
    fpos_acc = fglb.add_accessor(
        fglb.add_view(struct.pack(f"<{fn_verts * 3}f", *[c for p in fpos for c in p]),
                      GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, fn_verts, "VEC3", fpmin, fpmax,
    )
    fnrm_acc = fglb.add_accessor(
        fglb.add_view(struct.pack(f"<{fn_verts * 3}f", *[c for n in fnrm for c in n]),
                      GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, fn_verts, "VEC3",
    )
    fuv_acc = fglb.add_accessor(
        fglb.add_view(struct.pack(f"<{fn_verts * 2}f", *[c for u in fuv for c in u]),
                      GlbBuilder.ARRAY_BUFFER),
        GlbBuilder.FLOAT, fn_verts, "VEC2",
    )
    fidx_acc = fglb.add_accessor(
        fglb.add_view(struct.pack(f"<{len(fidx)}H", *fidx), GlbBuilder.ELEMENT_ARRAY_BUFFER),
        GlbBuilder.USHORT, len(fidx), "SCALAR",
    )
    fv_tex = fglb.add_view(png_bytes(ice_tex_path))
    fglb.doc["images"] = [{"bufferView": fv_tex, "mimeType": "image/png"}]
    fglb.doc["samplers"] = [{"magFilter": 9729, "minFilter": 9987, "wrapS": 10497, "wrapT": 10497}]
    fglb.doc["textures"] = [{"sampler": 0, "source": 0}]
    fglb.doc["materials"] = [{
        "name": "frozen_ice_mat", "doubleSided": True,
        "pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                 "metallicFactor": 0.0, "roughnessFactor": 0.12},
    }]
    fglb.doc["meshes"] = [{
        "name": "frozen_ice",
        "primitives": [{
            "attributes": {"POSITION": fpos_acc, "NORMAL": fnrm_acc, "TEXCOORD_0": fuv_acc},
            "indices": fidx_acc, "material": 0, "mode": 4,
        }],
    }]
    fglb.doc["nodes"] = [{"name": "frozen_ice", "mesh": 0}]
    fglb.doc["scenes"][0]["nodes"] = [0]

    frozen_glb = work_dir / "frozen_ice.glb"
    frozen_glb.write_bytes(fglb.to_glb())
    print(f"Exported {armor_glb} ({len(animations)} clips) and {frozen_glb} ({fn_verts} verts)")
    return armor_glb, frozen_glb, rock_tex_path, ice_tex_path


# ---------------------------------------------------------------------------
# Stage 2: Headless Blender worker
# ---------------------------------------------------------------------------

def _run_blender_worker(args: argparse.Namespace) -> int:
    import bpy
    import render_wizard_d2 as rw

    work_dir = Path(args.work_dir)
    renders_dir = work_dir / "renders"
    for sub in ("stone", "ice", "both", "frozen"):
        (renders_dir / sub).mkdir(parents=True, exist_ok=True)

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene

    class RenderCfg:
        size = FULL_SIZE
        samples = args.samples

    rw.setup_world(scene)
    rw.setup_lights(scene)
    rw.setup_camera(scene)
    rw.setup_render(scene, RenderCfg())
    scene.cycles.transparent_max_bounces = 4

    scene.render.use_border = True
    scene.render.use_crop_to_border = True
    scene.render.border_min_x = BORDER_X0 / float(FULL_SIZE)
    scene.render.border_max_x = BORDER_X1 / float(FULL_SIZE)
    scene.render.border_min_y = BORDER_Y_BLENDER_0 / float(FULL_SIZE)
    scene.render.border_max_y = BORDER_Y_BLENDER_1 / float(FULL_SIZE)

    root = bpy.data.objects.new("ArmorRoot", None)
    scene.collection.objects.link(root)

    def imp(path: Path):
        before = set(bpy.data.objects)
        objs = rw.import_glb(str(path))
        rw.prune_imported(objs)
        alive = [o for o in bpy.data.objects if o not in before]
        for o in alive:
            if o.parent is None:
                o.parent = root
        return alive

    wiz_objs = imp(Path(args.wizard_glb))
    arm_objs = imp(work_dir / "combined_armor.glb")
    frz_objs = imp(work_dir / "frozen_ice.glb")

    wiz_arm = next(o for o in wiz_objs if o.type == "ARMATURE")
    arm_arm = next(o for o in arm_objs if o.type == "ARMATURE")
    wiz_meshes = [o for o in wiz_objs if o.type == "MESH"]
    arm_meshes = [o for o in arm_objs if o.type == "MESH"]
    stone_obj = next(o for o in arm_meshes if "stone" in o.name.lower())
    ice_obj = next(o for o in arm_meshes if "ice" in o.name.lower())
    frz_obj = next(o for o in frz_objs if o.type == "MESH")

    # Apply Holdout matte to the wizard so back armor is occluded & shadows are cast.
    holdout_mat = bpy.data.materials.new("WizardHoldout")
    holdout_mat.use_nodes = True
    nt = holdout_mat.node_tree
    nt.nodes.clear()
    hnode = nt.nodes.new("ShaderNodeHoldout")
    onode = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(hnode.outputs["Holdout"], onode.inputs["Surface"])
    for o in wiz_meshes:
        o.data.materials.clear()
        o.data.materials.append(holdout_mat)

    def style_mat(obj, sat: float, val: float, rough: float, spec: float, em_str: float):
        for slot in obj.material_slots:
            mat = slot.material
            if not mat or not mat.use_nodes:
                continue
            tree = mat.node_tree
            for n in tree.nodes:
                if n.type != "BSDF_PRINCIPLED":
                    continue
                rw._set_input(n, ("Roughness",), rough)
                rw._set_input(n, ("Specular IOR Level", "Specular"), spec)
                base = n.inputs.get("Base Color")
                if base and base.is_linked:
                    src = base.links[0].from_socket
                    hsv = tree.nodes.new("ShaderNodeHueSaturation")
                    rw._set_input(hsv, ("Saturation",), sat)
                    rw._set_input(hsv, ("Value",), val)
                    tree.links.new(src, hsv.inputs["Color"])
                    tree.links.new(hsv.outputs["Color"], base)
                    rw._set_input(n, ("Emission Strength",), em_str)
                    em = n.inputs.get("Emission Color")
                    if em:
                        tree.links.new(hsv.outputs["Color"], em)

    style_mat(stone_obj, sat=0.95, val=1.55, rough=0.80, spec=0.28, em_str=0.05)
    style_mat(ice_obj,   sat=1.15, val=1.35, rough=0.15, spec=0.85, em_str=0.16)
    style_mat(frz_obj,   sat=1.10, val=1.60, rough=0.12, spec=0.90, em_str=0.22)

    def set_clip_and_sample(clip_name: str, frac: float):
        act_w = rw.assign_action(wiz_arm, clip_name)
        act_a = rw.assign_action(arm_arm, clip_name)
        act = act_w or act_a
        if act is None:
            scene.frame_set(0)
            return
        f0, f1 = act.frame_range
        if f1 <= f0:
            f1 = f0 + 1.0
        f_val = f0 + frac * (f1 - f0)
        whole = int(math.floor(f_val))
        scene.frame_set(whole, subframe=f_val - whole)

    t0 = time.time()
    rendered_count = 0

    # --- 1. Render 3 wizard-fitted holdout armor sets ---
    frz_obj.hide_render = True
    for o in wiz_meshes:
        o.hide_render = False

    dirs = [0] if args.test_smoke else list(range(NUM_DIRS))
    mode_bases = {}
    cur = 0
    for mname, clip, nframes, denom, step in ARMOR_MODES:
        mode_bases[mname] = (cur, clip, nframes, denom, step)
        cur += nframes

    # Render by (mode, frame, dir) so animation evaluation is minimized and
    # all 3 armor toggles reuse the exact posed skeleton without re-evaluating keyframes.
    for mname, (mbase, clip, nframes, denom, step) in mode_bases.items():
        frames_to_render = [0] if args.test_smoke else list(range(nframes))
        for fi in frames_to_render:
            frac = (fi * step) / float(denom)
            set_clip_and_sample(clip, frac)
            for d in dirs:
                deg = (45.0 + d * 22.5) % 360.0
                root.rotation_euler = (0.0, 0.0, math.radians(180.0 - deg))
                bpy.context.view_layer.update()
                fidx = d * FRAMES_PER_DIR + mbase + fi

                for tag, s_vis, i_vis in (("stone", True, False),
                                          ("ice",   False, True),
                                          ("both",  True, True)):
                    stone_obj.hide_render = not s_vis
                    ice_obj.hide_render = not i_vis
                    out_png = renders_dir / tag / f"f_{fidx:04d}.png"
                    scene.render.filepath = str(out_png)
                    bpy.ops.render.render(write_still=True)
                    rendered_count += 1

    # --- 2. Render vfx_frozen.dc6 frames (standalone, no wizard holdout) ---
    for o in wiz_meshes:
        o.hide_render = True
    stone_obj.hide_render = True
    ice_obj.hide_render = True
    frz_obj.hide_render = False

    # 0..3: Player Frozen crystal
    frz_obj.scale = (0.64, 0.64, 0.96)
    p_indices = [0] if args.test_smoke else list(range(PLAYER_FROZEN_COUNT))
    for k in p_indices:
        deg = k * 90.0
        root.rotation_euler = (0.0, 0.0, math.radians(180.0 - deg))
        bpy.context.view_layer.update()
        scene.render.filepath = str(renders_dir / "frozen" / f"f_{k:04d}.png")
        bpy.ops.render.render(write_still=True)
        rendered_count += 1

    # 4..7: Monster Frozen crystal
    frz_obj.scale = (0.52, 0.52, 0.78)
    m_indices = [0] if args.test_smoke else list(range(MONSTER_FROZEN_COUNT))
    for k in m_indices:
        deg = k * 90.0 + 30.0
        root.rotation_euler = (0.0, 0.0, math.radians(180.0 - deg))
        bpy.context.view_layer.update()
        idx = PLAYER_FROZEN_COUNT + k
        scene.render.filepath = str(renders_dir / "frozen" / f"f_{idx:04d}.png")
        bpy.ops.render.render(write_still=True)
        rendered_count += 1

    # 8..15: Elite Stone Armor standalone shell (no wizard holdout)
    frz_obj.hide_render = True
    stone_obj.hide_render = False
    set_clip_and_sample("idle", 0.0)
    arm_arm.scale = (0.92, 0.92, 0.92)
    e_indices = [0] if args.test_smoke else list(range(ELITE_STONE_COUNT))
    for k in e_indices:
        deg = (45.0 + k * 45.0) % 360.0
        root.rotation_euler = (0.0, 0.0, math.radians(180.0 - deg))
        bpy.context.view_layer.update()
        idx = PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT + k
        scene.render.filepath = str(renders_dir / "frozen" / f"f_{idx:04d}.png")
        bpy.ops.render.render(write_still=True)
        rendered_count += 1

    elapsed = time.time() - t0
    print(f"Blender rendered {rendered_count} frames in {elapsed:.1f}s ({elapsed/max(1,rendered_count):.3f}s/frame)")
    return 0


# ---------------------------------------------------------------------------
# Stage 3: Quantize + Pack DC6 + Generate C++ Header
# ---------------------------------------------------------------------------

def _pack_dc6s_and_header(
    work_dir: Path,
    out_dir: Path,
    header_path: Path,
    smoke: bool,
    preview_png: Path | None,
) -> None:
    import numpy as np
    from PIL import Image
    import dc6_verify
    import vfx_dc6_lib

    renders_dir = work_dir / "renders"
    palette = vfx_dc6_lib.FastPalette()
    out_dir.mkdir(parents=True, exist_ok=True)

    def load_frame(folder: str, fidx: int, fallback: Image.Image) -> Image.Image:
        p = renders_dir / folder / f"f_{fidx:04d}.png"
        if p.is_file():
            im = Image.open(p).convert("RGBA")
            if im.size != (CANVAS_W, CANVAS_H):
                im = im.resize((CANVAS_W, CANVAS_H), Image.LANCZOS)
            return im
        return fallback

    empty = Image.new("RGBA", (CANVAS_W, CANVAS_H), (0, 0, 0, 0))

    # Pack the 3 player armor sheets (opaque draw_mode=5)
    for tag, filename in (
        ("stone", "vfx_armor_stone.dc6"),
        ("ice",   "vfx_armor_ice.dc6"),
        ("both",  "vfx_armor_both.dc6"),
    ):
        sample0 = load_frame(tag, 0, empty)
        frames = []
        count = 1 if smoke else TOTAL_ARMOR_FRAMES
        for i in range(count):
            im = load_frame(tag, i, sample0 if smoke else empty)
            frames.append((im, 5))
        blob = vfx_dc6_lib.build_dc6_frames(frames, palette)
        dc6_path = out_dir / filename
        dc6_path.write_bytes(blob)
        print(f"Packed {dc6_path}: {len(blob)} bytes, {len(frames)} frames ({CANVAS_W}x{CANVAS_H})")

    # Pack vfx_frozen.dc6 (frames 0..7 translucent ice, 8..15 opaque elite stone)
    frozen_frames = []
    p0 = load_frame("frozen", 0, empty)
    m0 = load_frame("frozen", PLAYER_FROZEN_COUNT, p0)
    e0 = load_frame("frozen", PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT, empty)
    for i in range(TOTAL_FROZEN_FRAMES):
        if i < PLAYER_FROZEN_COUNT:
            im = load_frame("frozen", i, p0 if smoke else empty)
            frozen_frames.append((im, 1))
        elif i < PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT:
            im = load_frame("frozen", i, m0 if smoke else empty)
            frozen_frames.append((im, 1))
        else:
            im = load_frame("frozen", i, e0 if smoke else empty)
            frozen_frames.append((im, 5))
    fblob = vfx_dc6_lib.build_dc6_frames(frozen_frames, palette)
    fdc6_path = out_dir / "vfx_frozen.dc6"
    fdc6_path.write_bytes(fblob)
    print(f"Packed {fdc6_path}: {len(fblob)} bytes, {len(frozen_frames)} frames ({CANVAS_W}x{CANVAS_H})")

    # Emit src/shared/armor_sprites.hpp
    mode_bases = []
    cur = 0
    for mname, _clip, nframes, _denom, _step in ARMOR_MODES:
        mode_bases.append((mname, cur, nframes))
        cur += nframes

    lines = [
        "#pragma once",
        "",
        "// Auto-generated by tools/build_armor_vfx.py — DO NOT EDIT.",
        "// Blender-rendered Magicka 1 3D Stone/Ice/IcedEarth armors (Cycles Holdout)",
        "// and faceted 3D Frozen ice crystal shell.",
        "",
        "#include <cstdint>",
        "",
        "namespace magicka::armor_sprites {",
        "",
        'constexpr char kArmorStonePath[] = "data\\\\global\\\\ui\\\\magicka\\\\vfx_armor_stone";',
        'constexpr char kArmorIcePath[]   = "data\\\\global\\\\ui\\\\magicka\\\\vfx_armor_ice";',
        'constexpr char kArmorBothPath[]  = "data\\\\global\\\\ui\\\\magicka\\\\vfx_armor_both";',
        'constexpr char kFrozenPath[]     = "data\\\\global\\\\ui\\\\magicka\\\\vfx_frozen";',
        "",
        f"constexpr int kCanvasW = {CANVAS_W};",
        f"constexpr int kCanvasH = {CANVAS_H};",
        f"constexpr int kPivotX  = {PIVOT_X};",
        f"constexpr int kPivotY  = {PIVOT_Y};",
        "",
        f"constexpr int kNumDirs = {NUM_DIRS};",
        f"constexpr int kFramesPerDir = {FRAMES_PER_DIR};",
        f"constexpr int kArmorTotalFrames = {TOTAL_ARMOR_FRAMES};",
        "",
        "enum class PoseMode : std::uint8_t {",
        "    TN = 0,",
        "    NU = 1,",
        "    WL = 2,",
        "    RN = 3,",
        "    SC = 4,",
        "    GH = 5,",
        "};",
        "",
        "constexpr int kModeCount = 6;",
        "constexpr int kModeBase[kModeCount]  = {" + ", ".join(str(b) for _, b, _ in mode_bases) + "};",
        "constexpr int kModeFrames[kModeCount] = {" + ", ".join(str(n) for _, _, n in mode_bases) + "};",
        "",
        "inline int armor_frame_index(PoseMode mode, int dir16, int frame) {",
        "    const int m = static_cast<int>(mode);",
        "    const int d = dir16 & 15;",
        "    const int count = kModeFrames[m];",
        "    const int f = (count > 0) ? ((frame % count + count) % count) : 0;",
        "    return d * kFramesPerDir + kModeBase[m] + f;",
        "}",
        "",
        f"constexpr int kPlayerFrozenBase   = 0;",
        f"constexpr int kPlayerFrozenCount  = {PLAYER_FROZEN_COUNT};",
        f"constexpr int kMonsterFrozenBase  = {PLAYER_FROZEN_COUNT};",
        f"constexpr int kMonsterFrozenCount = {MONSTER_FROZEN_COUNT};",
        f"constexpr int kEliteStoneBase     = {PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT};",
        f"constexpr int kEliteStoneCount    = {ELITE_STONE_COUNT};",
        f"constexpr int kFrozenTotalFrames  = {TOTAL_FROZEN_FRAMES};",
        "",
        "}  // namespace magicka::armor_sprites",
        "",
    ]
    header_path.parent.mkdir(parents=True, exist_ok=True)
    header_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {header_path}")

    # Optional visual verification sheet of decoded quantized DC6 sprites!
    if preview_png is not None:
        vpal = dc6_verify.Palette(palette.path)

        def decode_from_dc6(path: Path, frame_idx: int) -> Image.Image:
            raw = path.read_bytes()
            _, _, _, _, dirs, fpd = dc6_verify.read_header(raw)
            ptrs = dc6_verify.read_pointers(raw, dirs * fpd)
            im, _ = dc6_verify.decode_frame(raw, ptrs[frame_idx], vpal)
            return im.convert("RGBA")

        # Sample dir 0 (SW), dir 4 (NW), dir 10 (E), dir 14 (S) for stone/ice/both + frozen/elite
        sample_dirs = [0] if smoke else [0, 4, 10, 14]
        rows_imgs = []
        for fname in ("vfx_armor_stone.dc6", "vfx_armor_ice.dc6", "vfx_armor_both.dc6"):
            p = out_dir / fname
            row = [decode_from_dc6(p, 0 if smoke else d * FRAMES_PER_DIR) for d in sample_dirs]
            rows_imgs.append(row)
        fp = out_dir / "vfx_frozen.dc6"
        rows_imgs.append([
            decode_from_dc6(fp, 0),
            decode_from_dc6(fp, PLAYER_FROZEN_COUNT),
            decode_from_dc6(fp, PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT),
            decode_from_dc6(fp, PLAYER_FROZEN_COUNT + MONSTER_FROZEN_COUNT + (0 if smoke else 2)),
        ])

        cols = max(len(r) for r in rows_imgs)
        sheet = Image.new("RGBA", (cols * CANVAS_W, len(rows_imgs) * CANVAS_H), (26, 36, 20, 255))
        for ri, row in enumerate(rows_imgs):
            for ci, im in enumerate(row):
                sheet.alpha_composite(im, (ci * CANVAS_W, ri * CANVAS_H))
        preview_png.parent.mkdir(parents=True, exist_ok=True)
        sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(preview_png)
        print(f"Saved quantized DC6 preview -> {preview_png}")


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

def parse_args(argv: list[str]) -> argparse.Namespace:
    if "--" in argv:
        argv = argv[argv.index("--") + 1:]
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--blender-worker", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--work-dir", default=str(CACHE_ROOT / "armor_vfx"))
    p.add_argument("--wizard-glb", default=str(WIZARD_GLB_DEFAULT))
    p.add_argument("--out-dir", default=str(DEFAULT_OUT_DIR))
    p.add_argument("--header", default=str(DEFAULT_HEADER))
    p.add_argument("--samples", type=int, default=10)
    p.add_argument("--preview-png", default=None)
    p.add_argument("--test-smoke", action="store_true",
                   help="render 1 dir x 1 frame per mode/set for fast smoke testing")
    p.add_argument("--skip-render", action="store_true",
                   help="repack existing renders in --work-dir without invoking Blender")
    return p.parse_args(argv)


def main() -> int:
    args = parse_args(sys.argv[1:])
    if args.blender_worker:
        return _run_blender_worker(args)

    work_dir = Path(args.work_dir)
    wizard_glb = Path(args.wizard_glb)
    out_dir = Path(args.out_dir)
    header_path = Path(args.header)

    if not args.skip_render:
        _export_assets(work_dir, wizard_glb)
        cmd = [
            "blender", "-b", "-P", str(Path(__file__).resolve()), "--",
            "--blender-worker",
            "--work-dir", str(work_dir),
            "--wizard-glb", str(wizard_glb),
            "--samples", str(args.samples),
        ]
        if args.test_smoke:
            cmd.append("--test-smoke")
        print("Running headless Blender render...")
        res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        for line in res.stdout.splitlines():
            if any(k in line for k in ("Blender rendered", "Error", "Traceback", "Exception")):
                print(line)
        if res.returncode != 0:
            print(res.stdout[-2000:])
            return res.returncode

    preview = Path(args.preview_png) if args.preview_png else None
    _pack_dc6s_and_header(work_dir, out_dir, header_path, args.test_smoke, preview)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
