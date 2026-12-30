#!/usr/bin/env python3
"""Reconstruct faithful Magicka 1 cues from XACT (.xsb + .xwb) to D2 WAVs.

Parses UI.xsb and Spells.xsb directly (instead of unxwb -b, which misaligns
cue names to wave indices), unpacks referenced .xwb wavebanks by exact 0-based
wave index, and mixes multi-track cues with their original XACT delays and
volumes into mono 22.05 kHz 16-bit PCM WAVs for Diablo II 1.13c.
"""

import json
import os
import re
import shutil
import struct
import subprocess
import sys
import wave
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
AUDIO_DIR = ROOT / "assets_raw" / "Content" / "Audio"
WORK_ROOT = Path("/tmp/magicka_wav")
RAW_ROOT = WORK_ROOT / "raw"
OUT_DIR = ROOT / "assets_d2" / "data" / "global" / "sfx" / "magicka"
MANIFEST_PATH = OUT_DIR / "sound_manifest.json"
UNXWB = ROOT / "tools" / "unxwb" / "unxwb"
FFMPEG = "ffmpeg"

MAX_WORKERS = min(16, (os.cpu_count() or 4))
_UNSAFE_CHARS = re.compile(r"[^A-Za-z0-9._-]+")

# Cues rendered with up to 4 random variations (paired with D2 Sounds.txt Group Size).
VARIATION_CUES = {
    "UI": {
        "ui_element_water",
        "ui_element_life",
        "ui_element_shield",
        "ui_element_cold",
        "ui_element_lightning",
        "ui_element_arcane",
        "ui_element_earth",
        "ui_element_fire",
    },
    "Spells": {
        "spell_fire_area",
        "spell_fire_self",
        "spell_cold_area",
        "spell_cold_self",
        "spell_water_area",
        "spell_water_self",
        "spell_earth_force",
        "spell_earth_area",
        "spell_earth_blast",
        "spell_ice_force",
        "spell_ice_area",
        "spell_lightning_area",
        "spell_lightning_hit",
        "spell_lightning_self",
        "spell_shield_self",
        "magick_fail",
    },
}

# One-shot cues whose XSB contains a looping ambient tail that should fade out
# cleanly when played as a one-shot in D2.
ONESHOT_CAP_SEC = {
    "spell_shield": 1.35,
    "spell_shield_lightning": 1.35,
    "spell_shield_self_cold": 1.50,
    "spell_shield_self_fire": 1.50,
    "spell_shield_self_lightning": 1.50,
    "spell_shield_self_steam": 1.50,
    "spell_shield_self_water": 1.50,
    "spell_lightning_beam": 0.95,
    "spell_fire_onfire": 1.60,
    "spell_water_drip": 1.20,
}

# Channeled loop cues are sliced into short crossfade-ready chunks (0.85s) so
# re-triggering every ~0.75s while holding RMB is seamless AND releasing RMB
# fades out quickly instead of leaving a 4-second tail.
CHANNEL_LOOP_CHUNK_SEC = 0.85


def sanitize_stem(stem):
    cleaned = _UNSAFE_CHARS.sub("_", stem.strip()).strip("._")
    return cleaned or "unnamed"


def parse_xsb(path):
    """Parse XACT SDBK v43/v45 soundbank into cue -> sound/clip definitions."""
    data = path.read_bytes()
    if len(data) < 0x4E or data[:4] != b"SDBK":
        raise ValueError(f"{path}: not an SDBK file")

    num_simple, num_complex = struct.unpack_from("<HH", data, 19)
    num_total_cues = struct.unpack_from("<H", data, 25)[0]
    num_wb = data[27]
    (
        off_simple,
        off_complex,
        _off_cue_names,
        _unk_off,
        _off_var_tables,
        _unk_off2,
        off_wb_names,
        _off_cue_hash,
        off_cue_hash_vals,
        _off_sounds,
    ) = struct.unpack_from("<10I", data, 34)

    wb_names = [
        data[off_wb_names + i * 64 : off_wb_names + (i + 1) * 64]
        .split(b"\x00", 1)[0]
        .decode("ascii", "replace")
        for i in range(num_wb)
    ]

    cue_names = []
    for i in range(num_total_cues):
        noff, _ = struct.unpack_from("<IH", data, off_cue_hash_vals + i * 6)
        end = data.find(b"\x00", noff)
        cue_names.append(data[noff:end].decode("ascii", "replace"))

    def parse_sound(so):
        flags = data[so]
        _cat, vol_raw, pitch_raw = struct.unpack_from("<HBh", data, so + 1)
        pos = so + 9
        is_complex = bool(flags & 0x01)
        has_rpcs = bool(flags & 0x0E)
        has_dsps = bool(flags & 0x10)
        clips = []

        if not is_complex:
            w_idx, wb_i = struct.unpack_from("<HB", data, pos)
            clips.append({
                "cvol": 180,
                "ts": 0,
                "loop": 0,
                "waves": [(wb_names[wb_i], w_idx)],
            })
        else:
            num_clips = data[pos]
            pos += 1
            if has_rpcs:
                pos += struct.unpack_from("<H", data, pos)[0]
            if has_dsps:
                pos += struct.unpack_from("<H", data, pos)[0]
            for _ in range(num_clips):
                c_vol = data[pos]
                clip_off = struct.unpack_from("<I", data, pos + 1)[0]
                pos += 9
                num_events = data[clip_off]
                epos = clip_off + 1
                for _ in range(num_events):
                    ev_info = struct.unpack_from("<I", data, epos)[0]
                    ev_id = ev_info & 0x1F
                    ts_ms = (ev_info >> 5) & 0xFFFF
                    epos += 6  # ev_info(4) + random_offset(2)
                    if ev_id == 0:  # StopEvent
                        epos += 2
                    elif ev_id == 1:  # PlayWaveEvent
                        epos += 2
                        w_idx, wb_i, loop_cnt = struct.unpack_from("<HBB", data, epos)
                        epos += 8
                        clips.append({
                            "cvol": c_vol,
                            "ts": ts_ms,
                            "loop": loop_cnt,
                            "waves": [(wb_names[wb_i], w_idx)],
                        })
                    elif ev_id == 3:  # PlayWaveEvent (variations)
                        epos += 2
                        loop_cnt = data[epos]
                        epos += 5
                        nvars, vfl = struct.unpack_from("<HH", data, epos)
                        epos += 8
                        vt = (vfl >> 3) & 0x7
                        wl = []
                        for _ in range(nvars):
                            if vt in (0, 1):
                                wi, wbi, _, _ = struct.unpack_from("<HBBB", data, epos)
                                epos += 5
                            else:
                                wi, wbi = struct.unpack_from("<HB", data, epos)
                                epos += 3
                            wl.append((wb_names[wbi], wi))
                        clips.append({
                            "cvol": c_vol,
                            "ts": ts_ms,
                            "loop": loop_cnt,
                            "waves": wl,
                        })
                    elif ev_id == 4:  # PlayWaveEvent (vol/pitch var)
                        epos += 2
                        w_idx, wb_i, loop_cnt = struct.unpack_from("<HBB", data, epos)
                        epos += 8 + 24
                        clips.append({
                            "cvol": c_vol,
                            "ts": ts_ms,
                            "loop": loop_cnt,
                            "waves": [(wb_names[wb_i], w_idx)],
                        })
                    elif ev_id == 6:  # PlayWaveEvent (variations + vol/pitch)
                        epos += 2
                        loop_cnt = data[epos]
                        epos += 5 + 24
                        nvars, vfl = struct.unpack_from("<HH", data, epos)
                        epos += 8
                        vt = (vfl >> 3) & 0x7
                        wl = []
                        for _ in range(nvars):
                            if vt in (0, 1):
                                wi, wbi, _, _ = struct.unpack_from("<HBBB", data, epos)
                                epos += 5
                            else:
                                wi, wbi = struct.unpack_from("<HB", data, epos)
                                epos += 3
                            wl.append((wb_names[wbi], wi))
                        clips.append({
                            "cvol": c_vol,
                            "ts": ts_ms,
                            "loop": loop_cnt,
                            "waves": wl,
                        })
                    else:
                        break
        return {"vol": vol_raw, "pitch": pitch_raw, "clips": clips}

    cues = {}
    for i in range(num_simple):
        _fl, so = struct.unpack_from("<BI", data, off_simple + i * 5)
        cues[cue_names[i]] = [parse_sound(so)]

    for i in range(num_complex):
        cidx = num_simple + i
        cname = cue_names[cidx]
        pos = off_complex + i * 15
        fl = data[pos]
        so_or_var = struct.unpack_from("<I", data, pos + 1)[0]
        if fl & 0x04:
            cues[cname] = [parse_sound(so_or_var)]
        else:
            n, vt_fl = struct.unpack_from("<HH", data, so_or_var)
            vt = (vt_fl >> 3) & 0x7
            vpos = so_or_var + 8
            sounds = []
            for _ in range(n):
                if vt == 1:
                    s_off, _, _ = struct.unpack_from("<IBB", data, vpos)
                    vpos += 6
                    sounds.append(parse_sound(s_off))
                elif vt == 3:
                    s_off, _, _, _ = struct.unpack_from("<IffI", data, vpos)
                    vpos += 16
                    sounds.append(parse_sound(s_off))
                elif vt == 0:
                    wi, wbi, _, _ = struct.unpack_from("<HBBB", data, vpos)
                    vpos += 5
                    sounds.append({
                        "vol": 180,
                        "pitch": 0,
                        "clips": [{"cvol": 180, "ts": 0, "loop": 0, "waves": [(wb_names[wbi], wi)]}],
                    })
                elif vt == 4:
                    wi, wbi = struct.unpack_from("<HB", data, vpos)
                    vpos += 3
                    sounds.append({
                        "vol": 180,
                        "pitch": 0,
                        "clips": [{"cvol": 180, "ts": 0, "loop": 0, "waves": [(wb_names[wbi], wi)]}],
                    })
            cues[cname] = sounds

    return wb_names, cues


def unpack_xwb_indexed(bank_name):
    """Unpack <bank_name>.xwb into /tmp/magicka_wav/raw/<bank_name>/000000xx.wav."""
    xwb_path = AUDIO_DIR / f"{bank_name}.xwb"
    if not xwb_path.is_file():
        return None
    outdir = RAW_ROOT / bank_name
    if outdir.exists():
        shutil.rmtree(outdir, ignore_errors=True)
    outdir.mkdir(parents=True, exist_ok=True)
    proc = subprocess.run(
        [str(UNXWB), "-d", str(outdir), str(xwb_path)],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip().splitlines()
        msg = detail[-1] if detail else "unxwb failed"
        raise RuntimeError(f"failed to unpack {xwb_path.name}: {msg}")
    return outdir


def wave_path(bank_name, wave_idx):
    return RAW_ROOT / bank_name / f"{wave_idx:08x}.wav"


def wav_duration(path):
    try:
        with wave.open(str(path), "rb") as wf:
            return wf.getnframes() / float(wf.getframerate())
    except Exception:
        return 0.0


def render_mix(layers, dst_path, is_loop=False, cap_sec=None):
    """Mix one or more (src_path, gain, delay_ms) layers into a 22.05kHz mono WAV."""
    valid_layers = [(p, g, d) for (p, g, d) in layers if p.is_file() and p.stat().st_size > 44]
    if not valid_layers:
        return False, "no valid input waves", 0.0

    cmd = [FFMPEG, "-y", "-loglevel", "error"]
    for src, _, _ in valid_layers:
        cmd.extend(["-i", str(src)])

    filters = []
    labels = []
    for idx, (_src, gain, delay_ms) in enumerate(valid_layers):
        chain = ["aformat=sample_fmts=fltp:sample_rates=22050:channel_layouts=mono"]
        if abs(gain - 1.0) > 1e-3:
            chain.append(f"volume={gain:.4f}")
        if delay_ms > 0 and not is_loop:
            chain.append(f"adelay={delay_ms}:all=1")
        lbl = f"s{idx}"
        filters.append(f"[{idx}:a]" + ",".join(chain) + f"[{lbl}]")
        labels.append(f"[{lbl}]")

    if len(labels) == 1:
        mix_lbl = labels[0]
        post = []
    else:
        dur_mode = "shortest" if is_loop else "longest"
        filters.append(
            "".join(labels)
            + f"amix=inputs={len(labels)}:duration={dur_mode}:dropout_transition=0:normalize=0[mixed]"
        )
        mix_lbl = "[mixed]"
        post = []

    post.append("alimiter=limit=0.95:attack=2:release=25:level=disabled")
    if cap_sec is not None:
        fade_d = min(0.25, cap_sec * 0.25)
        post.append(f"atrim=0:{cap_sec:.3f}")
        post.append(f"afade=t=out:st={max(0.0, cap_sec - fade_d):.3f}:d={fade_d:.3f}")
    elif is_loop:
        min_dur = min((wav_duration(p) for p, _, _ in valid_layers), default=0.5)
        chunk_dur = min(min_dur, CHANNEL_LOOP_CHUNK_SEC)
        if chunk_dur > 0.12:
            post.append(f"atrim=0:{chunk_dur:.3f}")
            post.append("afade=t=in:st=0:d=0.035")
            post.append(f"afade=t=out:st={max(0.04, chunk_dur - 0.065):.3f}:d=0.065")

    filters.append(f"{mix_lbl}" + ",".join(post) + "[out]")
    cmd.extend([
        "-filter_complex", ";".join(filters),
        "-map", "[out]",
        "-acodec", "pcm_s16le",
        "-ar", "22050",
        "-ac", "1",
        str(dst_path),
    ])

    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        return False, detail.splitlines()[-1] if detail else "ffmpeg failed", 0.0

    return True, "", wav_duration(dst_path)


def main():
    if shutil.which(FFMPEG) is None:
        print("error: ffmpeg not found on PATH")
        return 1
    if not UNXWB.is_file() or not os.access(UNXWB, os.X_OK):
        print(f"error: unxwb helper not found or not executable: {UNXWB}")
        return 1

    RAW_ROOT.mkdir(parents=True, exist_ok=True)
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    # Parse UI.xsb and Spells.xsb first to know exactly which wavebanks are needed.
    banks_to_parse = ("UI", "Spells")
    parsed_banks = {}
    needed_wavebanks = set()
    for bname in banks_to_parse:
        xsb_path = AUDIO_DIR / f"{bname}.xsb"
        wbs, cues = parse_xsb(xsb_path)
        parsed_banks[bname] = cues
        needed_wavebanks.update(wbs)
        print(f"Parsed {bname}.xsb: {len(cues)} cues, wavebanks={wbs}")

    for wb in sorted(needed_wavebanks):
        print(f"Unpacking {wb}.xwb by wave index ...")
        unpack_xwb_indexed(wb)

    # Remove stale WAVs so no misnamed files from earlier runs linger.
    for old_wav in OUT_DIR.glob("*.wav"):
        old_wav.unlink()

    jobs = []  # (dst_path, layers, is_loop, cap_sec, manifest_key, var_count)
    manifest = {}

    for bname, cues in parsed_banks.items():
        var_set = VARIATION_CUES.get(bname, set())
        for cname, sounds in sorted(cues.items()):
            # Filter UI bank to ui_element_* and ui_menu_* cues
            if bname == "UI" and not (cname.startswith("ui_element_") or cname.startswith("ui_menu_")):
                continue
            if not sounds:
                continue

            def xact_vol_to_gain(vol_byte: int, boost_db: float = 0.0) -> float:
                # XACT SDBK volume byte (0..255) encodes logarithmic dB attenuation
                # (~0.375 dB/step; 255 ≈ +6 dB, 239 ≈ 0 dB, 180 ≈ -22 dB).
                db = (float(vol_byte) - 239.0) * 0.375 + boost_db
                return max(0.05, min(1.5, 10.0 ** (db / 20.0)))

            valid_sounds = [
                (s, [c for c in s["clips"] if c.get("waves")])
                for s in sounds
            ]
            valid_sounds = [(s, cl) for s, cl in valid_sounds if cl]
            if not valid_sounds:
                continue

            sound, clips = valid_sounds[0]
            base_gain = xact_vol_to_gain(sound["vol"], boost_db=2.5)

            loop_clips = [c for c in clips if c["loop"] == 255]
            oneshot_clips = [c for c in clips if c["loop"] != 255]
            cap_sec = ONESHOT_CAP_SEC.get(cname)

            # Determine how many variations to emit (from cue-level sound list or clip waves).
            max_clip_vars = max(len(c["waves"]) for c in clips)
            max_vars = max(len(valid_sounds), max_clip_vars)
            num_vars = min(4, max_vars) if (cname in var_set and not loop_clips) else 1

            stem = f"{sanitize_stem(bname)}_{sanitize_stem(cname)}"

            if loop_clips and cap_sec is None:
                # Primary file = seamless loop of the looping tracks.
                loop_layers = [
                    (wave_path(c["waves"][0][0], c["waves"][0][1]), base_gain * xact_vol_to_gain(c["cvol"]), 0)
                    for c in loop_clips
                ]
                dst = OUT_DIR / f"{stem}.wav"
                jobs.append((dst, loop_layers, True, None, stem.lower(), 1))

                # If there are also startup burst clips, emit a _start variant.
                if oneshot_clips:
                    start_layers = [
                        (wave_path(c["waves"][0][0], c["waves"][0][1]), base_gain * xact_vol_to_gain(c["cvol"]), c["ts"])
                        for c in oneshot_clips
                    ]
                    dst_start = OUT_DIR / f"{stem}_start.wav"
                    jobs.append((dst_start, start_layers, False, None, f"{stem}_start".lower(), 1))
            else:
                for v in range(num_vars):
                    vsound, vclips = valid_sounds[v % len(valid_sounds)]
                    vgain = xact_vol_to_gain(vsound["vol"], boost_db=2.5)
                    layers = []
                    for c in vclips:
                        wb, wi = c["waves"][v % len(c["waves"])]
                        layers.append((wave_path(wb, wi), vgain * xact_vol_to_gain(c["cvol"]), c["ts"]))
                    suffix = "" if v == 0 else f"_v{v + 1}"
                    dst = OUT_DIR / f"{stem}{suffix}.wav"
                    gsize = num_vars if v == 0 else 0
                    jobs.append((dst, layers, False, cap_sec, f"{stem}{suffix}".lower(), gsize))

    print(f"Rendering {len(jobs)} cue WAV(s) with {MAX_WORKERS} worker(s) ...")
    successes = 0
    failures = 0
    with ThreadPoolExecutor(max_workers=MAX_WORKERS) as pool:
        futures = {
            pool.submit(render_mix, layers, dst, is_loop, cap_sec): (dst, mkey, gsize, is_loop)
            for (dst, layers, is_loop, cap_sec, mkey, gsize) in jobs
        }
        for future in as_completed(futures):
            dst, mkey, gsize, is_loop = futures[future]
            ok, detail, dur = future.result()
            if ok:
                successes += 1
                manifest[mkey] = {
                    "file": dst.name,
                    "group_size": gsize,
                    "is_loop": is_loop,
                    "duration_sec": round(dur, 3),
                }
            else:
                failures += 1
                print(f"  failed: {dst.name}: {detail}")

    MANIFEST_PATH.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(f"Done: {successes} succeeded, {failures} failed. Manifest: {MANIFEST_PATH}")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
