#!/usr/bin/env python3
"""Pack wizard render frames into D2 1.13c DCC/COF assets and AnimData.d2.

Reads rendered PNG frames produced by the render pipeline, encodes them as
Diablo II DCC animation containers, generates the SO COF descriptors and
patches the global AnimData.d2 so the client knows about the new framerates.

Two operating modes:

  full                 pack DCCs + COFs + AnimData.d2
  --cof-animdata-only  only COFs + AnimData.d2 (no DCC encoding)
"""

import argparse
import json
import os
import struct
import sys
from pathlib import Path

# --------------------------------------------------------------------------
# Mode table -- D2 mode -> (render mode, frames per direction, speed)
# --------------------------------------------------------------------------
MODE_MAP = {
    "TN": ("TN", 8, 128),
    "NU": ("NU", 8, 128),
    "WL": ("WL", 8, 256),
    "TW": ("WL", 8, 256),
    "RN": ("RN", 8, 256),
    "SC": ("SC", 12, 256),
    "S1": ("SC", 12, 256),
    "A1": ("SC", 12, 256),
    "A2": ("SC", 12, 256),
    "KK": ("SC", 12, 256),
    "TH": ("SC", 12, 256),
    "GH": ("GH", 8, 256),
    "BL": ("GH", 8, 256),
    "DT": ("DT", 12, 256),
    "DD": ("DD", 1, 256),
}

# Modes rendered as real DCC animations in full mode.
RENDER_MODES = ["TN", "NU", "WL", "RN", "SC", "GH", "DT"]

# Mode that is derived from another one instead of being rendered.
DERIVED_MODES = {"DD": ("DT", 11)}

# Stub layers: (subdir, frames per direction)
STUB_LAYERS = {"HD": 1, "LG": 8, "LA": 8, "RA": 8, "S1": 8, "S2": 12,
               "RH": 8, "LH": 8, "SH": 8}

COF_ROOT = Path("global/CHARS/SO/COF")
TR_ROOT = Path("global/CHARS/SO/TR")
ANIMDATA_REL = Path("global/AnimData.d2")

ARCS = ["Patch_D2.mpq", "d2exp.mpq", "d2char.mpq", "d2data.mpq"]

RECORD_SIZE = 160
ANIMDATA_SIZE = 570304
NUM_BUCKETS = 256


# --------------------------------------------------------------------------
# MPQ helpers
# --------------------------------------------------------------------------
def mpq_read(game_dir, mpq_path, mpqcli="mpqcli"):
    """Return the bytes of *mpq_path* from the first archive that has it."""
    import subprocess

    for arc in ARCS:
        result = subprocess.run(
            [mpqcli, "read", str(Path(game_dir) / arc), mpq_path],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
        )
        if result.returncode == 0 and result.stdout:
            return result.stdout
    return None


# --------------------------------------------------------------------------
# Listfile parsing
# --------------------------------------------------------------------------
def parse_listfile(listfile_path):
    """Scan the D2 listfile and collect SO COF / TR DCC / stub layer names.

    Returns dict with keys 'cof', 'tr', 'stubs':
      cof   -> list of (name, ) in listfile order
      tr    -> list of name
      stubs -> list of (sub, name)
    """
    prefix = "data\\global\\chars\\so\\"
    cof, tr, stubs = [], [], []
    seen_cof, seen_tr, seen_stub = set(), set(), set()

    for raw in Path(listfile_path).read_text(errors="replace").splitlines():
        line = raw.strip()
        if not line or not line.lower().startswith(prefix):
            continue
        rel = line[len(prefix):]
        parts = rel.split("\\")
        if len(parts) < 2:
            continue
        sub = parts[0].upper()
        name = parts[-1]
        stem = name.upper()

        if sub == "COF" and stem.endswith(".COF"):
            if stem not in seen_cof:
                seen_cof.add(stem)
                cof.append(stem)
        elif sub == "TR" and stem.endswith(".DCC"):
            if stem not in seen_tr:
                seen_tr.add(stem)
                tr.append(stem)
        elif sub in STUB_LAYERS and stem.endswith(".DCC"):
            key = (sub, stem)
            if key not in seen_stub:
                seen_stub.add(key)
                stubs.append(key)

    return {"cof": cof, "tr": tr, "stubs": stubs}


# --------------------------------------------------------------------------
# COF rewriting
# --------------------------------------------------------------------------
def rescale_frame_index(i, old_fpd, new_fpd):
    """Map keyframe index i from old_fpd to new_fpd scale."""
    if old_fpd <= 1:
        return 0
    return int(round(i * (new_fpd - 1) / (old_fpd - 1)))


def build_cof(src, new_fpd, new_speed):
    """Return a rewritten COF blob with new framerate/speed."""
    if len(src) < 28:
        raise ValueError("COF too short: %d bytes" % len(src))

    nl = src[0]
    old_fpd = src[1]
    nd = src[2]

    header = bytearray(src[:28])
    header[1] = new_fpd
    struct.pack_into("<I", header, 24, new_speed)

    # ---- layer descriptors: nl * 9 bytes -------------------------------
    layers_size = nl * 9
    layers = bytearray(src[28:28 + layers_size])
    if len(layers) != layers_size:
        raise ValueError("COF layer table truncated")

    for li in range(nl):
        off = li * 9
        comp_id = layers[off]
        if comp_id == 1:  # TR layer is the one that is shadow/selectable
            layers[off + 1] = 1
            layers[off + 2] = 1
        else:
            layers[off + 1] = 0
            layers[off + 2] = 0

    pos = 28 + layers_size

    # ---- old keyframe block (old_fpd bytes) ----------------------------
    old_frames = bytearray(src[pos:pos + old_fpd])
    if len(old_frames) != old_fpd:
        raise ValueError("COF keyframe block truncated")
    pos += old_fpd

    new_frames = bytearray(new_fpd)
    for i, value in enumerate(old_frames):
        if value:
            idx = rescale_frame_index(i, old_fpd, new_fpd)
            if 0 <= idx < new_fpd:
                new_frames[idx] = value

    # ---- priority table: nd * old_fpd * nl bytes -----------------------
    pri_size = nd * old_fpd * nl
    pri_src = src[pos:pos + pri_size]
    if len(pri_src) != pri_size:
        raise ValueError("COF priority table truncated")

    pri_dst = bytearray()
    for d in range(nd):
        base = d * old_fpd * nl
        frame0 = pri_src[base:base + nl]
        pri_dst += frame0 * new_fpd

    return bytes(header) + bytes(layers) + bytes(new_frames) + bytes(pri_dst)


def generate_cofs(settings, game_dir, out_data, listfile_entries):
    """Write every SO COF found in the listfile, rewritten for our framerates."""
    cof_names = listfile_entries["cof"]
    if not cof_names:
        print("WARNING: no SO COFs found in listfile")
        return 0

    out_dir = Path(out_data) / COF_ROOT
    out_dir.mkdir(parents=True, exist_ok=True)

    written = 0
    for name in cof_names:
        stem = name[:-4]  # strip .COF
        mode = stem[2:4].upper() if len(stem) >= 4 else ""
        if mode not in MODE_MAP:
            continue
        _, new_fpd, new_speed = MODE_MAP[mode]

        mpq_path = "data\\global\\chars\\SO\\COF\\" + name
        src = mpq_read(game_dir, mpq_path)
        if not src:
            print("WARNING: missing COF in MPQ: %s" % name)
            continue

        blob = build_cof(src, new_fpd, new_speed)
        (out_dir / name).write_bytes(blob)
        written += 1

    return written


# --------------------------------------------------------------------------
# AnimData.d2
# --------------------------------------------------------------------------
def patch_animdata(src):
    """Rescale SO records inside AnimData.d2 for our new framerates."""
    if len(src) != ANIMDATA_SIZE:
        raise ValueError("AnimData.d2 has unexpected size %d" % len(src))

    out = bytearray(src)
    pos = 0
    patched = 0

    for _bucket in range(NUM_BUCKETS):
        (count,) = struct.unpack_from("<I", out, pos)
        pos += 4
        for _ in range(count):
            start = pos
            name = bytes(out[start:start + 8])
            stem = name.rstrip(b"\x00")
            if len(stem) >= 4 and stem[:2].upper() == b"SO":
                mode = stem[2:4].decode("ascii", "replace").upper()
                if mode in MODE_MAP:
                    _, new_fpd, _speed = MODE_MAP[mode]
                    (old_fpd,) = struct.unpack_from("<I", out, start + 8)
                    flags = bytearray(out[start + 16:start + 160])

                    new_flags = bytearray(len(flags))
                    for i in range(min(old_fpd, len(flags))):
                        value = flags[i]
                        if value:
                            idx = rescale_frame_index(i, old_fpd, new_fpd)
                            if 0 <= idx < len(new_flags):
                                new_flags[idx] = value

                    struct.pack_into("<I", out, start + 8, new_fpd)
                    out[start + 16:start + 160] = new_flags
                    patched += 1
            pos += RECORD_SIZE

    return bytes(out), patched


def generate_animdata(settings, game_dir, out_data):
    src = mpq_read(game_dir, "data\\global\\AnimData.d2")
    if not src:
        raise SystemExit("ERROR: AnimData.d2 not found in any MPQ archive")

    blob, patched = patch_animdata(src)
    out_path = Path(out_data) / ANIMDATA_REL
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(blob)
    return patched


# --------------------------------------------------------------------------
# Full mode: DCC encoding
# --------------------------------------------------------------------------
def load_palette(path):
    data = Path(path).read_bytes()
    if len(data) < 768:
        raise SystemExit("ERROR: palette too small: %s" % path)
    return data[:768]


def load_manifest(renders_dir):
    path = Path(renders_dir) / "render_manifest.json"
    if not path.is_file():
        raise SystemExit("ERROR: render manifest missing: %s" % path)
    return json.loads(path.read_text())


def load_mode_frames(renders_dir, render_mode, fpd):
    """Load 16 directions x fpd PNG frames for a render mode."""
    from PIL import Image

    base = Path(renders_dir) / render_mode
    dirs = []
    for d in range(16):
        frames = []
        for f in range(fpd):
            png = base / ("dir_%02d" % d) / ("frame_%02d.png" % f)
            if not png.is_file():
                raise SystemExit("ERROR: missing frame: %s" % png)
            frames.append(Image.open(png).convert("RGBA"))
        dirs.append(frames)
    return dirs


def build_frame_set(renders_dir, mode_frames):
    """Assemble the mode -> 16x fpd image grid dict used by the encoder."""
    out = {}
    for mode in RENDER_MODES:
        _, fpd, _speed = MODE_MAP[mode]
        out[mode] = load_mode_frames(renders_dir, mode, fpd)

    # DD is 16 dirs x 1 frame, taken from a single frame of the DT render.
    src_mode, src_frame = DERIVED_MODES["DD"]
    out["DD"] = [[dir_frames[src_frame % len(dir_frames)]]
                 for dir_frames in out[src_mode]]
    return out


def generate_dccs(settings, out_data, listfile_entries, manifest):
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import dcc_codec

    palette = dcc_codec.load_palette(settings.palette)
    pivot_x = float(manifest.get("pivot_x", 80.0))
    pivot_y = float(manifest.get("pivot_y", 111.0))

    frame_sets = build_frame_set(settings.renders_dir, None)

    encoded_modes = {}
    for render_mode, frames in frame_sets.items():
        blob = dcc_codec.encode_dcc(frames, palette, pivot_x, pivot_y)
        info = dcc_codec.verify_dcc(blob)
        print("Encoded %-2s DCC: %d bytes, %d dirs x %d frames, %d opaque px" % (
            render_mode, len(blob), info["dirs"], info["fpd"], info["opaque_pixels"]))
        encoded_modes[render_mode] = blob

    stub_cache = {}
    for fpd in sorted({v[1] for v in MODE_MAP.values()}):
        blob = dcc_codec.make_stub_dcc(16, fpd)
        dcc_codec.verify_dcc(blob)
        stub_cache[fpd] = blob

    # ---- TR DCCs -------------------------------------------------------
    tr_dir = Path(out_data) / TR_ROOT
    tr_dir.mkdir(parents=True, exist_ok=True)
    tr_written = 0
    # Ensure A2HTH and MED/HVY death TR files are covered alongside listfile entries.
    tr_names = list(listfile_entries["tr"])
    tr_set = {n.upper() for n in tr_names}
    for mode_extra in ("A2", "DD", "DT"):
        for armor in ("LIT", "MED", "HVY"):
            extra = "SOTR%s%sHTH.DCC" % (armor, mode_extra)
            if extra not in tr_set:
                tr_names.append(extra)
                tr_set.add(extra)
    for name in tr_names:
        mode = name[7:9].upper()
        if mode not in MODE_MAP:
            print("WARNING: unknown TR mode in %s" % name)
            continue
        render_mode = MODE_MAP[mode][0]
        (tr_dir / name).write_bytes(encoded_modes[render_mode])
        tr_written += 1

    # ---- stub layers ---------------------------------------------------
    stub_entries = list(listfile_entries["stubs"])
    stub_set = {(s.upper(), n.upper()) for s, n in stub_entries}
    for sub in ("HD", "LG", "LA", "RA", "S1", "S2"):
        for armor in ("LIT", "MED", "HVY"):
            extra = "SO%s%sA2HTH.DCC" % (sub, armor)
            if (sub, extra) not in stub_set:
                stub_entries.append((sub, extra))
    stub_written = 0
    for sub, name in stub_entries:
        stem = name[:-4]
        mode = stem[7:9].upper() if len(stem) >= 9 else ""
        fpd = MODE_MAP[mode][1] if mode in MODE_MAP else 1
        stub_dir = Path(out_data) / "global/CHARS/SO" / sub
        stub_dir.mkdir(parents=True, exist_ok=True)
        (stub_dir / name).write_bytes(stub_cache[fpd])
        stub_written += 1

    return tr_written, stub_written


# --------------------------------------------------------------------------
# CLI
# --------------------------------------------------------------------------
def parse_args(argv=None):
    ap = argparse.ArgumentParser(
        description="Pack wizard renders into D2 DCC/COF/AnimData assets.")
    ap.add_argument("--renders-dir",
                    default=str(Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "d2-magica" / "wizard_renders"),
                    help="directory with rendered PNG frames + manifest")
    ap.add_argument("--out-data", default="assets_d2/data",
                    help="output data directory")
    ap.add_argument("--palette",
                    default="assets_d2/palettes/units_pal.dat",
                    help="D2 units palette (768 bytes)")
    ap.add_argument("--listfile", default="tools/d2_listfile.txt",
                    help="D2 listfile for SO asset enumeration")
    ap.add_argument("--game-dir", default="game",
                    help="game directory holding the MPQ archives")
    ap.add_argument("--cof-animdata-only", action="store_true",
                    help="only generate COFs + AnimData.d2, skip DCC packing")
    return ap.parse_args(argv)


def main(argv=None):
    settings = parse_args(argv)

    listfile_entries = parse_listfile(settings.listfile)

    print("SO COFs found : %d" % len(listfile_entries["cof"]))
    print("SO TR DCCs    : %d" % len(listfile_entries["tr"]))
    print("SO stub DCCs  : %d" % len(listfile_entries["stubs"]))

    cofs = generate_cofs(settings, settings.game_dir, settings.out_data,
                         listfile_entries)
    patched = generate_animdata(settings, settings.game_dir,
                                settings.out_data)

    tr_written = stub_written = 0
    if not settings.cof_animdata_only:
        manifest = load_manifest(settings.renders_dir)
        tr_written, stub_written = generate_dccs(settings, settings.out_data,
                                                 listfile_entries, manifest)

    print("--- summary ---")
    print("COFs written    : %d" % cofs)
    print("AnimData records: %d patched" % patched)
    if settings.cof_animdata_only:
        print("DCC packing     : skipped (--cof-animdata-only)")
    else:
        print("TR DCCs written : %d" % tr_written)
        print("Stub DCCs       : %d" % stub_written)
    print("Output data dir : %s" % settings.out_data)
    return 0


if __name__ == "__main__":
    sys.exit(main())
