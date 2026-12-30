#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
VERSION=""
OUT_DIR="$ROOT/dist"
NO_BUILD=0
SKIP_TESTS=0
DRY_RUN=0

usage() {
  cat <<'EOF'
usage: package_release.sh [options]

Build and package a standalone Diablo II: Magicka release ZIP.
  --version <ver>   release version/tag (default: git tag or v0.1.2)
  --out-dir <dir>   output directory (default: <repo>/dist)
  --no-build        skip native cmake build of build/MagickaMod.dll
  --skip-tests      skip native test_core build and run
  --dry-run         print planned actions without writing files
  -h, --help        show this help and exit
EOF
}

while (($# > 0)); do
  case "$1" in
    --version)
      if (($# < 2)); then echo "error: --version requires a value" >&2; exit 2; fi
      VERSION="$2"
      shift 2
      ;;
    --version=*)
      VERSION="${1#*=}"
      shift
      ;;
    --out-dir)
      if (($# < 2)); then echo "error: --out-dir requires a path" >&2; exit 2; fi
      OUT_DIR="$2"
      shift 2
      ;;
    --out-dir=*)
      OUT_DIR="${1#*=}"
      shift
      ;;
    --no-build)
      NO_BUILD=1
      shift
      ;;
    --skip-tests)
      SKIP_TESTS=1
      shift
      ;;
    --dry-run)
      DRY_RUN=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "error: unknown argument: $1" >&2
      usage >&2
      exit 2
      ;;
  esac
done

if [[ -z "$VERSION" ]]; then
  VERSION="$(git -C "$ROOT" describe --tags --exact-match 2>/dev/null || echo v0.1.2)"
fi
if [[ ! "$VERSION" =~ ^[A-Za-z0-9._-]+$ || "$VERSION" == *".."* || "$VERSION" == -* ]]; then
  echo "error: invalid version: $VERSION" >&2
  exit 2
fi

ASSETS="$ROOT/assets_d2/data/global"
DLL="$ROOT/build/MagickaMod.dll"
STAGE="$OUT_DIR/d2-magica-$VERSION"
ZIP="$OUT_DIR/d2-magica-$VERSION.zip"

EXCEL_TABLES=(CharStats.txt Missiles.txt MonStats.txt Sounds.txt States.txt)

run() {
  if ((DRY_RUN)); then
    printf '[dry-run] %s\n' "$*"
  else
    printf '+ %s\n' "$*"
    "$@"
  fi
}

# 1. Native unit tests (no Wine / no D2 required).
if ((!SKIP_TESTS)); then
  if ((DRY_RUN)); then
    TEST_BIN="<test-tmpdir>/d2_magicka_test_core"
  else
    TEST_TMP="$(mktemp -d)"
    trap 'rm -rf "$TEST_TMP"' EXIT
    TEST_BIN="$TEST_TMP/d2_magicka_test_core"
  fi
  run g++ -std=c++17 -O2 -I"$ROOT/src" \
    "$ROOT/src/core/magicka_core.cpp" \
    "$ROOT/src/core/upgrades.cpp" \
    "$ROOT/src/core/monster_tactics.cpp" \
    "$ROOT/src/shared/net_protocol.cpp" \
    "$ROOT/src/tests/test_core.cpp" \
    -o "$TEST_BIN"
  if ((!DRY_RUN)); then
    "$TEST_BIN"
  fi
fi

# 2. Build the 32-bit Windows mod DLL via MinGW toolchain.
if ((!NO_BUILD)); then
  if [[ ! -f "$ROOT/build/CMakeCache.txt" ]]; then
    run cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw32-toolchain.cmake"
  elif ! grep -q '^CMAKE_BUILD_TYPE:STRING=Release$' "$ROOT/build/CMakeCache.txt"; then
    run cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release
  fi
  run cmake --build "$ROOT/build" -j"$(nproc)"
fi

# 3. Verify required assets.
for req in \
  "$ASSETS/AnimData.d2" \
  "$ASSETS/CHARS" \
  "$ASSETS/missiles/magicka" \
  "$ASSETS/sfx/magicka" \
  "$ASSETS/ui/magicka" \
  "$ROOT/installer/Install.bat" \
  "$ROOT/installer/install.ps1" \
  "$ROOT/installer/install.sh" \
  "$ROOT/installer/README.txt" \
  "$ROOT/scripts/Play.bat" \
  "$ROOT/scripts/play.sh" \
  "$ROOT/assets_d2/icon.png" \
  "$ROOT/LICENSE"; do
  if [[ ! -e "$req" ]]; then
    echo "error: missing required asset: ${req#$ROOT/}" >&2
    exit 1
  fi
done
for t in "${EXCEL_TABLES[@]}"; do
  if [[ ! -f "$ASSETS/excel/$t" ]]; then
    echo "error: missing required Excel table: $t" >&2
    exit 1
  fi
done
shopt -s nullglob
BIN_CACHES=("$ASSETS/excel"/*.bin)
shopt -u nullglob
if ((${#BIN_CACHES[@]} > 0)); then
  echo "error: stale .bin Excel caches found in assets_d2/data/global/excel" >&2
  exit 1
fi
if [[ ! -f "$DLL" ]]; then
  if ((DRY_RUN && !NO_BUILD)); then
    echo "[dry-run] note: build/MagickaMod.dll not present yet; build step would produce it"
  else
    echo "error: missing build artifact: build/MagickaMod.dll" >&2
    exit 1
  fi
fi

if ((DRY_RUN)); then
  echo "[dry-run] would stage release at $STAGE"
  echo "[dry-run] would create $ZIP and $ZIP.sha256"
  exit 0
fi

# 4. Stage release tree (installers, launchers, README, and DLL at archive root).
rm -rf "$STAGE"
mkdir -p "$STAGE/data/global/excel" "$STAGE/data/global/missiles" \
  "$STAGE/data/global/sfx" "$STAGE/data/global/ui"

cp -f "$DLL" "$STAGE/MagickaMod.dll"
cp -f "$ASSETS/AnimData.d2" "$STAGE/data/global/AnimData.d2"
cp -a "$ASSETS/CHARS" "$STAGE/data/global/CHARS"
for t in "${EXCEL_TABLES[@]}"; do
  cp -f "$ASSETS/excel/$t" "$STAGE/data/global/excel/$t"
done
cp -a "$ASSETS/missiles/magicka" "$STAGE/data/global/missiles/magicka"
cp -a "$ASSETS/sfx/magicka" "$STAGE/data/global/sfx/magicka"
rm -f "$STAGE/data/global/sfx/magicka/sound_manifest.json"
cp -a "$ASSETS/ui/magicka" "$STAGE/data/global/ui/magicka"

cp -f "$ROOT/installer/Install.bat" "$STAGE/Install.bat"
cp -f "$ROOT/installer/install.ps1" "$STAGE/install.ps1"
cp -f "$ROOT/installer/install.sh" "$STAGE/install.sh"
chmod +x "$STAGE/install.sh"
cp -f "$ROOT/installer/README.txt" "$STAGE/README.txt"

cp -f "$ROOT/scripts/Play.bat" "$STAGE/Play.bat"
cp -f "$ROOT/scripts/play.sh" "$STAGE/play.sh"
chmod +x "$STAGE/play.sh"
cp -f "$ROOT/assets_d2/icon.png" "$STAGE/icon.png"
cp -f "$ROOT/LICENSE" "$STAGE/LICENSE"

# 5. Create archive (prefer zip binary, fallback to python3 zipfile).
mkdir -p "$OUT_DIR"
rm -f "$ZIP" "$ZIP.sha256"
if command -v zip >/dev/null 2>&1; then
  (cd "$OUT_DIR" && zip -rq "$(basename -- "$ZIP")" "$(basename -- "$STAGE")")
else
  python3 - "$OUT_DIR" "$(basename -- "$STAGE")" "$(basename -- "$ZIP")" <<'PY'
import os, sys, zipfile
out_dir, stage_name, zip_name = sys.argv[1:4]
stage = os.path.join(out_dir, stage_name)
with zipfile.ZipFile(os.path.join(out_dir, zip_name), "w", zipfile.ZIP_DEFLATED) as zf:
    for root, _dirs, files in os.walk(stage):
        for name in files:
            full = os.path.join(root, name)
            zf.write(full, os.path.relpath(full, out_dir))
PY
fi

# 6. Checksum.
if command -v sha256sum >/dev/null 2>&1; then
  (cd "$OUT_DIR" && sha256sum "$(basename -- "$ZIP")" > "$(basename -- "$ZIP").sha256")
else
  (cd "$OUT_DIR" && shasum -a 256 "$(basename -- "$ZIP")" > "$(basename -- "$ZIP").sha256")
fi

SIZE="$(wc -c < "$ZIP" | tr -d ' ')"
COUNT="$(find "$STAGE" -type f | wc -l | tr -d ' ')"
printf 'archive: %s\n' "$ZIP"
printf 'size: %s bytes\n' "$SIZE"
printf 'files: %s\n' "$COUNT"
printf 'sha256: %s\n' "$ZIP.sha256"
