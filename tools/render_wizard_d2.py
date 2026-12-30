#!/usr/bin/env python3
"""Headless Blender renderer for the wizard model (D2 16-direction sprite sheets).

Invoked as:
    blender -b -P tools/render_wizard_d2.py -- [args]

Produces <out-dir>/<MODE>/dir_<dd>/frame_<ff>.png for every mode and every one of
the 16 Diablo II directions, plus <out-dir>/render_manifest.json describing the
output so downstream DC6 packing knows the pivot and frame layout.
"""

import argparse
import json
import math
import os
import shutil
import sys
from pathlib import Path

import bpy

# ---------------------------------------------------------------------------
# Constants
# ---------------------------------------------------------------------------

# D2 16-direction non-linear order (clockwise degrees from South):
# 4 diagonals (SW, NW, NE, SE) -> 4 cardinals (S, W, N, E) -> 8 intermediates.
D2_DIR_DEGREES = [
    45.0, 135.0, 225.0, 315.0,     # SW, NW, NE, SE
    0.0, 90.0, 180.0, 270.0,       # S, W, N, E
    22.5, 67.5, 112.5, 157.5,      # SSW .. SSE
    202.5, 247.5, 292.5, 337.5,
]

# mode -> (clip_name, n_frames, looping)
MODES = {
    'TN': ('idle', 8, True),
    'NU': ('idle_agg', 8, True),
    'WL': ('move_walk', 8, True),
    'RN': ('move_run', 8, True),
    'SC': ('cast_force_push', 12, False),
    'GH': ('hit_slide', 8, False),
    'DT': ('die', 12, False),
}
MODE_ORDER = ['TN', 'NU', 'WL', 'RN', 'SC', 'GH', 'DT']

ORTHO_SCALE = 3.8
CAM_ANGLE_DEG = 60.0  # 30 deg above the horizon (2:1 dimetry)
PIVOT_Z = 0.85        # world point the camera aims at
CAM_DISTANCE = 10.0


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

DEFAULT_CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "d2-magica"
DEFAULT_GLB = DEFAULT_CACHE / "wizard_model" / "wizard.glb"
DEFAULT_OUT_DIR = DEFAULT_CACHE / "wizard_renders"


def parse_args():
    argv = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    p = argparse.ArgumentParser(prog='render_wizard_d2.py')
    p.add_argument('--glb', default=str(DEFAULT_GLB))
    p.add_argument('--out-dir', default=str(DEFAULT_OUT_DIR))
    p.add_argument('--size', type=int, default=160)
    p.add_argument('--samples', type=int, default=12)
    p.add_argument('--test-single-frame', action='store_true')
    p.add_argument('--modes', default=None,
                   help='comma-separated subset of ' + ','.join(MODE_ORDER))
    return p.parse_args(argv)


def parse_modes(raw):
    if not raw:
        return list(MODE_ORDER)
    out = []
    for chunk in raw.split(','):
        name = chunk.strip().upper()
        if name in MODES and name not in out:
            out.append(name)
    if not out:
        raise SystemExit('no valid --modes value in %r (expected subset of %s)'
                         % (raw, ','.join(MODE_ORDER)))
    return out


def pivot_xy(size):
    """Screen-space pixel position of world origin (0, 0, 0)."""
    pivot_x = size / 2.0
    pivot_y = size * (1.0 - (-PIVOT_Z * math.sin(math.radians(CAM_ANGLE_DEG))
                             / (ORTHO_SCALE / 2.0))) / 2.0
    return pivot_x, pivot_y


# ---------------------------------------------------------------------------
# Scene construction
# ---------------------------------------------------------------------------

def import_glb(path):
    if not os.path.isfile(path):
        raise SystemExit('GLB not found: %s' % path)
    before = set(bpy.data.objects)
    try:
        bpy.ops.import_scene.gltf(filepath=path)
    except Exception:
        try:
            bpy.ops.preferences.addon_enable(module='io_scene_gltf2')
        except Exception:
            pass
        bpy.ops.import_scene.gltf(filepath=path)
    return [o for o in bpy.data.objects if o not in before]


def remove_object(obj):
    try:
        bpy.data.objects.remove(obj, do_unlink=True)
    except Exception:
        pass


def prune_imported(imported):
    """Drop glb cameras/lights and any helper meshes (e.g. 'Icosphere')."""
    scene = bpy.context.scene
    for obj in imported:
        if obj.type in {'CAMERA', 'LIGHT'}:
            remove_object(obj)

    for obj in [o for o in scene.objects if o.type == 'MESH']:
        name = obj.name.lower()
        verts = len(obj.data.vertices) if obj.data else 0
        if 'icosphere' in name or 'helper' in name or verts <= 100:
            remove_object(obj)


def _set_input(node, names, value):
    for name in names:
        sock = node.inputs.get(name)
        if sock is not None:
            try:
                sock.default_value = value
                return True
            except Exception:
                pass
    return False


def _bright_contrast_idname():
    """Blender 5.x names the shader node 'ShaderNodeBrightContrast'."""
    for name in ('ShaderNodeBrightContrast', 'ShaderNodeBrightnessContrast',
                 'ShaderNodeMixRGB'):
        if hasattr(bpy.types, name):
            return name
    return 'ShaderNodeMixRGB'


def brighten_material(mat):
    """Boost readability so dark robe folds survive the 256-color D2 palette."""
    if mat is None or not mat.use_nodes or mat.node_tree is None:
        return
    tree = mat.node_tree
    for node in tree.nodes:
        if node.type != 'BSDF_PRINCIPLED':
            continue

        _set_input(node, ('Roughness',), 0.65)
        _set_input(node, ('Specular IOR Level', 'Specular'), 0.3)

        base = node.inputs.get('Base Color')
        color_out = None
        if base is not None and base.is_linked:
            src = base.links[0].from_socket
            hsv = tree.nodes.new('ShaderNodeHueSaturation')
            hsv.location = (node.location.x - 240.0, node.location.y)
            _set_input(hsv, ('Saturation',), 1.25)
            _set_input(hsv, ('Value',), 1.75)
            tree.links.new(src, hsv.inputs['Color'])
            tree.links.new(hsv.outputs['Color'], base)
            color_out = hsv.outputs['Color']

        # Subtle self-colored emission preserves robe hue in deep shadows without lifting black hood void.
        _set_input(node, ('Emission Strength',), 0.08)
        emission = node.inputs.get('Emission Color')
        if emission is not None and color_out is not None:
            tree.links.new(color_out, emission)


def brighten_wizard_materials(mesh_objects):
    seen = set()
    for obj in mesh_objects:
        for slot in obj.material_slots:
            mat = slot.material
            if mat is None or mat.name in seen:
                continue
            seen.add(mat.name)
            brighten_material(mat)


def build_root():
    """Parent all imported top-level objects under a rotatable container."""
    scene = bpy.context.scene
    root = bpy.data.objects.new('WizardRoot', None)
    root.empty_display_size = 0.5
    scene.collection.objects.link(root)
    for obj in list(scene.objects):
        if obj is root or obj.parent is not None:
            continue
        obj.parent = root
        obj.matrix_parent_inverse = root.matrix_world.inverted()
    return root


def setup_world(scene):
    world = bpy.data.worlds.new('WizardWorld')
    world.use_nodes = True
    bg = world.node_tree.nodes.get('Background')
    if bg is None:
        bg = world.node_tree.nodes.new('ShaderNodeBackground')
        out = world.node_tree.nodes.get('World Output')
        if out is not None:
            world.node_tree.links.new(bg.outputs['Background'], out.inputs['Surface'])
    bg.inputs['Color'].default_value = (0.8, 0.8, 0.8, 1.0)
    bg.inputs['Strength'].default_value = 0.35
    scene.world = world


def add_sun(scene, name, energy, rot_deg, color):
    light = bpy.data.lights.new(name, 'SUN')
    light.energy = energy
    light.color = color
    light.angle = math.radians(4.0)
    obj = bpy.data.objects.new(name, light)
    obj.rotation_euler = tuple(math.radians(a) for a in rot_deg)
    obj.location = (0.0, 0.0, 6.0)
    scene.collection.objects.link(obj)
    return obj


def setup_lights(scene):
    add_sun(scene, 'KeySun', 4.0, (50.0, 10.0, -35.0), (1.0, 0.92, 0.80))
    add_sun(scene, 'FillSun', 1.8, (65.0, 0.0, 140.0), (0.72, 0.83, 1.0))
    add_sun(scene, 'RimSun', 1.5, (45.0, 0.0, 180.0), (0.88, 0.92, 1.0))


def setup_camera(scene):
    angle = math.radians(CAM_ANGLE_DEG)
    cam_data = bpy.data.cameras.new('WizardCam')
    cam_data.type = 'ORTHO'
    cam_data.ortho_scale = ORTHO_SCALE
    cam = bpy.data.objects.new('WizardCam', cam_data)
    cam.rotation_euler = (angle, 0.0, 0.0)
    cam.location = (
        0.0,
        -CAM_DISTANCE * math.sin(angle),
        CAM_DISTANCE * math.cos(angle) + PIVOT_Z,
    )
    scene.collection.objects.link(cam)
    scene.camera = cam
    return cam


def setup_render(scene, args):
    scene.render.engine = 'CYCLES'
    scene.cycles.device = 'CPU'
    scene.cycles.samples = args.samples
    scene.cycles.use_denoising = False
    scene.cycles.use_adaptive_sampling = False
    scene.cycles.max_bounces = 2
    scene.cycles.diffuse_bounces = 1
    scene.cycles.glossy_bounces = 1
    scene.cycles.volume_bounces = 0

    scene.render.film_transparent = True
    scene.render.resolution_percentage = 100
    scene.render.resolution_x = args.size
    scene.render.resolution_y = args.size
    scene.render.image_settings.file_format = 'PNG'
    scene.render.image_settings.color_mode = 'RGBA'
    scene.render.image_settings.color_depth = '8'
    scene.view_settings.view_transform = 'Standard'
    try:
        scene.view_settings.look = 'None'
    except Exception:
        pass


# ---------------------------------------------------------------------------
# Animation
# ---------------------------------------------------------------------------

def find_action(clip_name):
    actions = list(bpy.data.actions)
    low = clip_name.lower()
    for act in actions:
        if act.name == clip_name:
            return act
    for act in actions:
        tail = act.name.lower().split('|')[-1]
        if tail == low or act.name.lower().endswith('|' + low):
            return act
    for act in actions:
        if low in act.name.lower():
            return act
    return None


def assign_action(arm, clip_name):
    act = find_action(clip_name)
    if arm is None or act is None:
        return None
    arm.animation_data_create()
    ad = arm.animation_data
    ad.use_nla = False
    ad.action = act
    slots = getattr(act, 'slots', None)
    if slots is not None and len(slots) > 0:
        try:
            ad.action_slot = slots[0]
        except Exception:
            pass
    return act


def sample_frame(scene, f0, f1, i, n_frames, looping):
    if n_frames <= 1:
        frac = 0.0
    elif looping:
        frac = i / float(n_frames)
    else:
        frac = i / float(n_frames - 1)
    f_val = f0 + frac * (f1 - f0)
    whole = int(math.floor(f_val))
    scene.frame_set(whole, subframe=f_val - whole)


# ---------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------

def ensure_dir(path, private=False):
    if not private:
        os.makedirs(path, exist_ok=True)
        return
    missing = []
    current = os.path.abspath(path)
    while not os.path.exists(current):
        missing.append(current)
        parent = os.path.dirname(current)
        if parent == current:
            break
        current = parent
    for directory in reversed(missing):
        os.mkdir(directory, 0o700)


def render_all(args, scene, root, arm, modes, out_dir, pivot):
    single = args.test_single_frame
    private = (out_dir == str(DEFAULT_OUT_DIR))
    ensure_dir(out_dir, private)
    rendered = []

    for mode in modes:
        clip_name, n_frames, looping = MODES[mode]
        act = assign_action(arm, clip_name)
        if act is None:
            print('[warn] mode %s: action %r not found, rendering rest pose'
                  % (mode, clip_name))
            f0 = f1 = 0.0
            n_frames = 1 if single else n_frames
        else:
            f0, f1 = act.frame_range
            if f1 <= f0:
                f1 = f0 + 1.0

        dirs = list(enumerate(D2_DIR_DEGREES))
        if single:
            dirs = [(0, D2_DIR_DEGREES[0])]

        for dir_idx, deg in dirs:
            root.rotation_euler = (0.0, 0.0, math.radians(180.0 - deg))
            dir_out = os.path.join(out_dir, mode, 'dir_%02d' % dir_idx)
            ensure_dir(dir_out, private)

            n = 1 if single else n_frames
            for i in range(n):
                sample_frame(scene, f0, f1, i, n_frames, looping)
                bpy.context.view_layer.update()
                path = os.path.join(dir_out, 'frame_%02d.png' % i)
                scene.render.filepath = path
                bpy.ops.render.render(write_still=True)
                rendered.append(path)

    if single:
        src = os.path.join(out_dir, 'TN', 'dir_00', 'frame_00.png')
        if os.path.isfile(src):
            shutil.copyfile(src, os.path.join(out_dir, 'test_single_frame.png'))
    return rendered


def write_manifest(args, modes, out_dir, pivot_x, pivot_y, frames):
    manifest = {
        'glb': os.path.abspath(args.glb),
        'size': args.size,
        'samples': args.samples,
        'pivot_x': pivot_x,
        'pivot_y': pivot_y,
        'modes': list(modes),
        'dir_degrees': list(D2_DIR_DEGREES),
        'mode_table': {m: {'clip': MODES[m][0],
                           'n_frames': MODES[m][1],
                           'looping': MODES[m][2]} for m in modes},
        'image_pattern': '<MODE>/dir_<dd:02d>/frame_<ff:02d>.png',
        'test_single_frame': bool(args.test_single_frame),
        'frames_rendered': len(frames),
    }
    path = os.path.join(out_dir, 'render_manifest.json')
    with open(path, 'w', encoding='utf-8') as fh:
        json.dump(manifest, fh, indent=2, sort_keys=True)
        fh.write('\n')
    return path


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------

def main():
    args = parse_args()
    modes = parse_modes(args.modes)
    if args.test_single_frame:
        modes = ['TN']

    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene

    imported = import_glb(args.glb)
    prune_imported(imported)

    wizard_meshes = [o for o in scene.objects if o.type == 'MESH']
    if not wizard_meshes:
        raise SystemExit('no wizard mesh imported from %s' % args.glb)
    brighten_wizard_materials(wizard_meshes)

    arm = next((o for o in scene.objects if o.type == 'ARMATURE'), None)
    if arm is None:
        print('[warn] no armature in %s; rendering static poses' % args.glb)

    root = build_root()
    setup_world(scene)
    setup_lights(scene)
    setup_camera(scene)
    setup_render(scene, args)

    pivot_x, pivot_y = pivot_xy(args.size)
    frames = render_all(args, scene, root, arm, modes, args.out_dir,
                        (pivot_x, pivot_y))
    manifest_path = write_manifest(args, modes, args.out_dir, pivot_x, pivot_y,
                                   frames)

    print('[ok] rendered %d frame(s) -> %s' % (len(frames), args.out_dir))
    print('[ok] manifest -> %s' % manifest_path)
    print('[ok] pivot = (%.4f, %.4f)' % (pivot_x, pivot_y))
    return 0


if __name__ == '__main__':
    sys.exit(main())
