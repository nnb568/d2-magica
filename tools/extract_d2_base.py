#!/usr/bin/env python3
"""Extract the base Diablo II palettes and validate core data tables.

Palettes are resolved case-insensitively against tools/d2_listfile.txt and
pulled from the game MPQ archives in priority order:

    game/d2data.mpq
    game/d2exp.mpq
    game/Patch_D2.mpq

Later archives overwrite earlier ones when they contain a palette. The
extracted files must be exactly 768 bytes. Existing Excel tables are never
modified; they are only validated.
"""

from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LISTFILE = ROOT / "tools" / "d2_listfile.txt"
ARCHIVES = [
    ROOT / "game" / "d2data.mpq",
    ROOT / "game" / "d2exp.mpq",
    ROOT / "game" / "Patch_D2.mpq",
]

PALETTES = {
    "data/global/palette/act1/pal.dat": ROOT / "assets_d2" / "palettes" / "act1_pal.dat",
    "data/global/palette/units/pal.dat": ROOT / "assets_d2" / "palettes" / "units_pal.dat",
}

EXCEL_FILES = [
    "Skills.txt",
    "Missiles.txt",
    "Sounds.txt",
    "States.txt",
    "CharStats.txt",
]
EXCEL_DIR = ROOT / "assets_d2" / "data" / "global" / "excel"

PALETTE_SIZE = 768


def normalize(path: str) -> str:
    """Normalize separators and case for listfile/MPQ comparisons."""
    return path.replace("\\", "/").strip("/").lower()


def resolve_listfile_entries(listfile: Path) -> dict[str, str]:
    """Map normalized palette paths to their exact listfile spelling."""
    wanted = {normalize(p) for p in PALETTES}
    resolved: dict[str, str] = {}
    with listfile.open("r", encoding="utf-8", errors="replace") as handle:
        for line in handle:
            entry = line.strip()
            if not entry:
                continue
            key = normalize(entry)
            if key in wanted and key not in resolved:
                resolved[key] = entry
    missing = wanted - resolved.keys()
    if missing:
        raise SystemExit(
            "error: palette(s) missing from {}: {}".format(
                listfile, ", ".join(sorted(missing))
            )
        )
    return resolved


def read_from_archive(mpqcli: str, archive: Path, mpq_path: str) -> bytes | None:
    """Return file bytes from the archive, or None when it is absent."""
    try:
        result = subprocess.run(
            [mpqcli, "read", str(archive), mpq_path],
            capture_output=True,
            timeout=300,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired) as exc:
        print(f"  warning: {archive.name}: {exc}", file=sys.stderr)
        return None

    if result.returncode != 0:
        return None
    return result.stdout


def main() -> int:
    mpqcli = shutil.which("mpqcli")
    if mpqcli is None:
        print("error: mpqcli not found on PATH", file=sys.stderr)
        return 1

    if not LISTFILE.is_file():
        print(f"error: listfile not found: {LISTFILE}", file=sys.stderr)
        return 1

    try:
        entries = resolve_listfile_entries(LISTFILE)
    except OSError as exc:
        print(f"error: cannot read {LISTFILE}: {exc}", file=sys.stderr)
        return 1

    providers: dict[str, str] = {}

    for archive in ARCHIVES:
        if not archive.is_file():
            print(f"warning: archive not found, skipping: {archive}", file=sys.stderr)
            continue

        for key, output in PALETTES.items():
            data = read_from_archive(mpqcli, archive, entries[key])
            if data is None:
                continue
            if len(data) != PALETTE_SIZE:
                print(
                    f"  warning: {archive.name}: {key} is {len(data)} bytes "
                    f"(expected {PALETTE_SIZE}), skipping",
                    file=sys.stderr,
                )
                continue
            output.parent.mkdir(parents=True, exist_ok=True)
            output.write_bytes(data)
            providers[key] = archive.name

    ok = True

    for key, output in PALETTES.items():
        source = providers.get(key, "none")
        if not output.is_file():
            print(f"FAIL {key}: not extracted")
            ok = False
            continue
        size = output.stat().st_size
        status = "OK" if size == PALETTE_SIZE else "FAIL"
        if size != PALETTE_SIZE:
            ok = False
        print(
            f"{status} {output.relative_to(ROOT)}: {size} bytes "
            f"(source: {source})"
        )

    if EXCEL_DIR.is_dir():
        for name in EXCEL_FILES:
            path = EXCEL_DIR / name
            if path.is_file() and path.stat().st_size > 0:
                print(f"OK   {path.relative_to(ROOT)}: {path.stat().st_size} bytes")
            else:
                print(f"FAIL {path.relative_to(ROOT)}: missing or empty")
                ok = False
    else:
        print(f"FAIL {EXCEL_DIR.relative_to(ROOT)}: directory missing")
        ok = False

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
