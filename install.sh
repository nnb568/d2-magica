#!/usr/bin/env bash
# Install MagickaMod.dll and D2 data assets into the dev game directory and
# build/update a standalone game release with auto-updated wineprefix.
# Idempotent; never touches game/save/ or game/PlugY.ini.
set -euo pipefail

DRY_RUN=0
NO_BUILD=0
DEV_ONLY=0
RELEASE_DIR="${D2_MAGICKA_RELEASE_DIR:-$HOME/games/Diablo II - Magicka}"

usage() {
  cat <<'EOF'
usage: install.sh [-n|--dry-run] [--no-build] [--dev-only] [--release-dir <path>] [-h|--help]

Install MagickaMod.dll and D2 data assets into the game directory and maintain
a standalone release directory (Linux Wine + Windows portable).
  -n, --dry-run            show actions without changing anything
  --no-build               skip the cmake auto-build of build/MagickaMod.dll
  --dev-only               only update ./game, skip release maintenance
  --release-dir <path>     release directory (default: ~/games/Diablo II - Magicka)
  -h, --help               show this help and exit
EOF
}

while (($# > 0)); do
  case "$1" in
    -n|--dry-run)
      DRY_RUN=1
      shift
      ;;
    --no-build)
      NO_BUILD=1
      shift
      ;;
    --dev-only)
      DEV_ONLY=1
      shift
      ;;
    --release-dir)
      if (($# < 2)); then
        echo "error: --release-dir requires a path" >&2
        exit 2
      fi
      RELEASE_DIR="$2"
      shift 2
      ;;
    --release-dir=*)
      RELEASE_DIR="${1#*=}"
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

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DLL="$ROOT/build/MagickaMod.dll"
GAME_DIR="$ROOT/game"
GAME_DLL="$GAME_DIR/MagickaMod.dll"
ASSETS_DATA="$ROOT/assets_d2/data"
GAME_DATA="$GAME_DIR/data"
SRC_EXCEL="$ASSETS_DATA/global/excel"
DST_EXCEL="$GAME_DATA/global/excel"
PLUGY_INI="$GAME_DIR/PlugY.ini"
SCRIPTS_DIR="$ROOT/scripts"
ICON_PNG="$ROOT/assets_d2/icon.png"

BASE_FILES=(
  Game.exe "Diablo II.exe" D2VidTst.exe D2.LNG binkw32.dll Bnclient.dll D2Client.dll
  D2CMP.dll D2Common.dll D2DDraw.dll D2Direct3D.dll D2Game.dll D2Gdi.dll D2gfx.dll
  D2Glide.dll D2Lang.dll D2Launch.dll D2MCPClient.dll D2Multi.dll D2Net.dll D2sound.dll
  D2Win.dll Fog.dll ijl11.dll SmackW32.dll Storm.dll d2char.mpq d2data.mpq d2exp.mpq
  d2music.mpq d2sfx.mpq d2speech.mpq d2video.mpq D2XMUSIC.MPQ d2xtalk.mpq d2xvideo.mpq
  Patch_D2.mpq PlugY.exe PlugY.dll ddraw.dll glide3x.dll d2gl.mpq d2fps.dll
  SGD2FreeRes.dll SGD2FreeRes.mpq
)
BASE_DIRS=(
  PlugY data/assets data/local data/SGD2FreeResolution data/shaders
)
SEED_FILES=(d2gl.ini d2fps.ini SGD2FreeResolution.json default.key)

say() { printf '%s\n' "$*"; }
warn() { printf 'warning: %s\n' "$*" >&2; }

win_escape() {
  local p="${1%/}" q='' i c
  p="${p#/}"
  for ((i = 0; i < ${#p}; i++)); do
    c="${p:i:1}"
    if [[ "$c" == "/" || "$c" == "\\" ]]; then
      q+='\\'
    else
      q+="$c"
    fi
  done
  printf '%s%s' 'Z:\\' "$q"
}

patch_user_reg() {
  local reg="$1" dir="$2"
  [[ -f "$reg" ]] || return 0
  local install win_prog win_save
  install="$(win_escape "$dir")"
  win_prog="${install}"'\\Diablo II.exe'
  win_save="${install}"'\\save\\'
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] patch registry paths in '$reg' -> '$dir'"
    return 0
  fi
  local tmp="${reg}.tmp.$$"
  if ! REG_INSTALL="$install" REG_PROGRAM="$win_prog" REG_SAVE="$win_save" awk '
    BEGIN { IGNORECASE = 1; in_sec = 0; n = 0 }
    { lines[++n] = $0 }
    function flush() {
      if (in_sec) {
        if (!seen_i) printf "\"InstallPath\"=\"%s\"%s\n", ENVIRON["REG_INSTALL"], crlf
        if (!seen_p) printf "\"Program\"=\"%s\"%s\n", ENVIRON["REG_PROGRAM"], crlf
        if (!seen_s) printf "\"Save Path\"=\"%s\"%s\n", ENVIRON["REG_SAVE"], crlf
      }
      in_sec = 0
    }
    END {
      crlf = (n > 0 && lines[1] ~ /\r$/) ? "\r" : ""
      for (i = 1; i <= n; i++) {
        line = lines[i]
        has_cr = (line ~ /\r$/)
        sub(/\r$/, "", line)
        eol = has_cr ? "\r" : ""
        if (line ~ /^[[:space:]]*\[/) {
          flush()
          if (line ~ /^\[Software\\\\Blizzard Entertainment\\\\Diablo II\]/) {
            in_sec = 1; seen_i = 0; seen_p = 0; seen_s = 0
          }
          printf "%s%s\n", line, eol
          continue
        }
        if (in_sec) {
          if (line ~ /^[[:space:]]*"InstallPath"[[:space:]]*=/) {
            printf "\"InstallPath\"=\"%s\"%s\n", ENVIRON["REG_INSTALL"], eol
            seen_i = 1; continue
          }
          if (line ~ /^[[:space:]]*"Program"[[:space:]]*=/) {
            printf "\"Program\"=\"%s\"%s\n", ENVIRON["REG_PROGRAM"], eol
            seen_p = 1; continue
          }
          if (line ~ /^[[:space:]]*"Save Path"[[:space:]]*=/) {
            printf "\"Save Path\"=\"%s\"%s\n", ENVIRON["REG_SAVE"], eol
            seen_s = 1; continue
          }
        }
        printf "%s%s\n", line, eol
      }
      flush()
    }
  ' "$reg" > "$tmp"; then
    rm -f "$tmp"
    warn "failed to update $reg"
    return 0
  fi
  if cmp -s "$tmp" "$reg"; then
    rm -f "$tmp"
  else
    mv -f "$tmp" "$reg"
    say "updated: $reg"
  fi
}

patch_plugy_ini() {
  local src="$1" dst="$2"
  awk '
    BEGIN { IGNORECASE = 1; n = 0; sec = ""; s_param = 0; s_dll = 0; s_act = 0; s_path = 0 }
    { lines[++n] = $0 }
    function flush() {
      if (sec == "LAUNCHING" && !s_param) printf "Param=-3dfx -direct -txt%s\n", crlf
      if (sec == "GENERAL" && !s_dll) printf "DllToLoad=MagickaMod.dll%s\n", crlf
      if (sec == "SAVEPATH") {
        if (!s_act) printf "ActiveSavePathChange=1%s\n", crlf
        if (!s_path) printf "SavePath=save\\%s\n", crlf
      }
      sec = ""
    }
    END {
      crlf = (n > 0 && lines[1] ~ /\r$/) ? "\r" : ""
      for (i = 1; i <= n; i++) {
        line = lines[i]
        has_cr = (line ~ /\r$/)
        sub(/\r$/, "", line)
        eol = has_cr ? "\r" : ""
        if (line ~ /^[[:space:]]*\[/) {
          flush()
          if (line ~ /^[[:space:]]*\[LAUNCHING\][[:space:]]*$/) { sec = "LAUNCHING"; s_param = 0 }
          else if (line ~ /^[[:space:]]*\[GENERAL\][[:space:]]*$/) { sec = "GENERAL"; s_dll = 0 }
          else if (line ~ /^[[:space:]]*\[SAVEPATH\][[:space:]]*$/) { sec = "SAVEPATH"; s_act = 0; s_path = 0 }
          printf "%s%s\n", line, eol
          continue
        }
        if (sec == "LAUNCHING" && line ~ /^[[:space:]]*Param[[:space:]]*=/) {
          printf "Param=-3dfx -direct -txt%s\n", eol; s_param = 1; continue
        }
        if (sec == "GENERAL" && line ~ /^[[:space:]]*DllToLoad[[:space:]]*=/) {
          printf "DllToLoad=MagickaMod.dll%s\n", eol; s_dll = 1; continue
        }
        if (sec == "SAVEPATH" && line ~ /^[[:space:]]*ActiveSavePathChange[[:space:]]*=/) {
          printf "ActiveSavePathChange=1%s\n", eol; s_act = 1; continue
        }
        if (sec == "SAVEPATH" && line ~ /^[[:space:]]*SavePath[[:space:]]*=/) {
          printf "SavePath=save\\%s\n", eol; s_path = 1; continue
        }
        printf "%s%s\n", line, eol
      }
      flush()
    }
  ' "$src" > "$dst"
}

check_plugy_ini() {
  local ini="$1" label="$2" check_param="${3:-0}"
  if [[ ! -f "$ini" ]]; then
    if [[ $DRY_RUN -eq 1 ]]; then
      say "[dry-run] check ${label}PlugY.ini (missing)"
    else
      warn "${label}PlugY.ini not found; add 'DllToLoad=MagickaMod.dll' under [GENERAL]"
    fi
    return 0
  fi
  if ! awk '
    BEGIN { IGNORECASE = 1 }
    { sub(/\r$/, "") }
    /^[[:space:]]*\[/ { in_general = ($0 ~ /^[[:space:]]*\[GENERAL\][[:space:]]*$/); next }
    in_general && $0 ~ /^[[:space:]]*DllToLoad2?[[:space:]]*(=|.*\|)[[:space:]]*MagickaMod\.dll([[:space:]]*\||[[:space:]]*$)/ { found = 1 }
    END { exit(found ? 0 : 1) }
  ' "$ini"; then
    warn "${label}PlugY.ini: set 'DllToLoad=MagickaMod.dll' under [GENERAL] (file left untouched)"
  fi
  if [[ "$check_param" == "1" ]] && ! grep -qiE '^[[:space:]]*Param=.*-direct' "$ini"; then
    warn "${label}PlugY.ini: add '-direct' to Param under [LAUNCHING] (file left untouched)"
  fi
}

sync_assets() {
  local dst="$1" label="$2"
  if [[ ! -d "$ASSETS_DATA" ]]; then
    say "skip: assets_d2/data/ not found"
    return 0
  fi
  local dst_excel="$dst/global/excel"
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] rsync -a --exclude '*.bin' '$ASSETS_DATA/' -> '$dst/'"
    say "[dry-run] purge '${dst_excel}/*.bin' (spreadsheet caches)"
  else
    mkdir -p "$dst"
    rsync -a --exclude '*.bin' "$ASSETS_DATA/" "$dst/"
  fi

  for sub in global/sfx/magicka global/ui/magicka global/missiles/magicka; do
    if [[ -d "$ASSETS_DATA/$sub" ]]; then
      if [[ $DRY_RUN -eq 1 ]]; then
        say "[dry-run] rsync -a --delete '$ASSETS_DATA/$sub/' -> '$dst/$sub/'"
      else
        mkdir -p "$dst/$sub"
        rsync -a --delete "$ASSETS_DATA/$sub/" "$dst/$sub/"
      fi
    fi
  done

  if compgen -G "$SRC_EXCEL/*.txt" >/dev/null; then
    shopt -s nullglob
    local bins=("$dst_excel"/*.bin)
    shopt -u nullglob
    if (( ${#bins[@]} )); then
      local bin
      for bin in "${bins[@]}"; do
        if [[ $DRY_RUN -eq 1 ]]; then
          say "[dry-run] rm -f '$bin'"
        else
          rm -f -- "$bin"
        fi
      done
    fi
  fi
  say "synced: assets_d2/data -> ${label}"
}

install_script_file() {
  local src="$1" dst="$2" mode="$3"
  [[ -f "$src" ]] || { warn "missing source: $src"; return 0; }
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] install -m $mode '$src' -> '$dst'"
  else
    mkdir -p "$(dirname -- "$dst")"
    install -m "$mode" "$src" "$dst"
  fi
}

if [[ ! -d "$GAME_DIR" ]]; then
  warn "game directory not found: $GAME_DIR"
  exit 1
fi

# 0) Auto-build DLL when missing or stale
NEEDS_BUILD=0
if [[ ! -f "$BUILD_DLL" ]]; then
  NEEDS_BUILD=1
elif [[ "$ROOT/CMakeLists.txt" -nt "$BUILD_DLL" ]]; then
  NEEDS_BUILD=1
elif [[ -n "$(find "$ROOT/src" -type f -newer "$BUILD_DLL" -print -quit 2>/dev/null || true)" ]]; then
  NEEDS_BUILD=1
fi
if [[ $NEEDS_BUILD -eq 1 ]]; then
  if [[ $NO_BUILD -eq 1 ]]; then
    say "skip build (--no-build)"
  elif [[ $DRY_RUN -eq 1 ]]; then
    if [[ ! -f "$ROOT/build/CMakeCache.txt" ]]; then
      say "[dry-run] cmake -S '$ROOT' -B '$ROOT/build' -DCMAKE_TOOLCHAIN_FILE='$ROOT/cmake/mingw32-toolchain.cmake'"
    fi
    say "[dry-run] cmake --build '$ROOT/build' -j$(nproc)"
  else
    say "building: build/MagickaMod.dll"
    if [[ ! -f "$ROOT/build/CMakeCache.txt" ]]; then
      cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw32-toolchain.cmake"
    fi
    cmake --build "$ROOT/build" -j"$(nproc)"
  fi
fi

# 1) Dev game directory: DLL
if [[ -f "$BUILD_DLL" ]]; then
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] cp '$BUILD_DLL' -> '$GAME_DLL'"
  elif [[ -f "$GAME_DLL" ]] && cmp -s "$BUILD_DLL" "$GAME_DLL"; then
    say "up to date: game/MagickaMod.dll"
  else
    cp -f "$BUILD_DLL" "$GAME_DLL"
    say "installed: game/MagickaMod.dll"
  fi
else
  warn "build/MagickaMod.dll not found; skipping DLL copy"
fi

# 2) Dev game assets
sync_assets "$GAME_DATA" "game/data"

# 3) Dev PlugY.ini check (read-only)
check_plugy_ini "$PLUGY_INI" "game/" 0

if [[ $DEV_ONLY -eq 1 ]]; then
  if [[ $DRY_RUN -eq 1 ]]; then
    say "done (dry-run)"
  else
    say "done"
  fi
  exit 0
fi

# 4) Standalone release directory
GAME_REAL="$(realpath -m -- "$GAME_DIR")"
RELEASE_REAL="$(realpath -m -- "$RELEASE_DIR")"
if [[ "$RELEASE_REAL" == "$GAME_REAL" ]]; then
  echo "error: release directory must not be the dev game directory ($GAME_DIR)" >&2
  exit 1
fi
if [[ -e "$RELEASE_DIR" && ! -d "$RELEASE_DIR" ]]; then
  echo "error: release path exists and is not a directory: $RELEASE_DIR" >&2
  exit 1
fi
if [[ $DRY_RUN -eq 0 ]]; then
  mkdir -p "$RELEASE_DIR"
else
  say "[dry-run] mkdir -p '$RELEASE_DIR'"
fi

# 4a) Base runtime allowlist
for f in "${BASE_FILES[@]}"; do
  src="$GAME_DIR/$f"
  dst="$RELEASE_DIR/$f"
  if [[ ! -f "$src" ]]; then
    warn "base file missing in game dir: $f"
    continue
  fi
  if [[ ! -f "$dst" || "$src" -nt "$dst" || "$(stat -c %s "$src")" != "$(stat -c %s "$dst")" ]]; then
    if [[ $DRY_RUN -eq 1 ]]; then
      say "[dry-run] cp --reflink=auto -p '$src' -> '$dst'"
    else
      cp --reflink=auto -p "$src" "$dst"
      say "installed: release/$f"
    fi
  fi
done

for d in "${BASE_DIRS[@]}"; do
  src="$GAME_DIR/$d"
  dst="$RELEASE_DIR/$d"
  if [[ ! -d "$src" ]]; then
    warn "base directory missing in game dir: $d"
    continue
  fi
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] rsync -a '$src/' -> '$dst/'"
  else
    mkdir -p "$dst"
    rsync -a "$src/" "$dst/"
    say "installed: release/$d/"
  fi
done

# 4b) Seed user configs once if missing
for f in "${SEED_FILES[@]}"; do
  src="$GAME_DIR/$f"
  dst="$RELEASE_DIR/$f"
  [[ -f "$src" ]] || { warn "seed config missing in game dir: $f"; continue; }
  if [[ -f "$dst" ]]; then
    continue
  fi
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] seed '$src' -> '$dst'"
  else
    cp --reflink=auto -p "$src" "$dst"
    say "seeded: release/$f"
  fi
done

if [[ ! -f "$RELEASE_DIR/PlugY.ini" ]]; then
  if [[ -f "$GAME_DIR/PlugY.ini" ]]; then
    if [[ $DRY_RUN -eq 1 ]]; then
      say "[dry-run] seed patched '$GAME_DIR/PlugY.ini' -> '$RELEASE_DIR/PlugY.ini'"
    else
      tmp="$RELEASE_DIR/PlugY.ini.tmp.$$"
      patch_plugy_ini "$GAME_DIR/PlugY.ini" "$tmp"
      mv -f "$tmp" "$RELEASE_DIR/PlugY.ini"
      say "seeded: release/PlugY.ini (patched)"
    fi
  else
    warn "game/PlugY.ini missing; cannot seed release PlugY.ini"
  fi
fi

# 4c) Sync mod DLL, assets, scripts & icon
if [[ -f "$BUILD_DLL" ]]; then
  dst="$RELEASE_DIR/MagickaMod.dll"
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] cp '$BUILD_DLL' -> '$dst'"
  elif [[ -f "$dst" ]] && cmp -s "$BUILD_DLL" "$dst"; then
    say "up to date: release/MagickaMod.dll"
  else
    cp -f "$BUILD_DLL" "$dst"
    say "installed: release/MagickaMod.dll"
  fi
else
  warn "build/MagickaMod.dll not found; skipping release DLL copy"
fi

sync_assets "$RELEASE_DIR/data" "release/data"
install_script_file "$SCRIPTS_DIR/play.sh" "$RELEASE_DIR/play.sh" 0755
install_script_file "$SCRIPTS_DIR/Play.bat" "$RELEASE_DIR/Play.bat" 0644
install_script_file "$ICON_PNG" "$RELEASE_DIR/icon.png" 0644

# 4d) Bootstrap wineprefix once from repo wineprefix
RELEASE_PREFIX="$RELEASE_DIR/wineprefix"
if [[ ! -d "$RELEASE_PREFIX" ]]; then
  if [[ -d "$ROOT/wineprefix" ]]; then
    if [[ $DRY_RUN -eq 1 ]]; then
      say "[dry-run] cp -a --reflink=auto '$ROOT/wineprefix' -> '$RELEASE_PREFIX'"
      say "[dry-run] patch registry paths in '$RELEASE_PREFIX/user.reg' -> '$RELEASE_DIR'"
    else
      cp -a --reflink=auto "$ROOT/wineprefix" "$RELEASE_PREFIX"
      say "bootstrapped: release/wineprefix"
      patch_user_reg "$RELEASE_PREFIX/user.reg" "$RELEASE_DIR"
    fi
  else
    warn "repo wineprefix not found; Wine will initialize a fresh prefix on first play.sh run"
  fi
else
  patch_user_reg "$RELEASE_PREFIX/user.reg" "$RELEASE_DIR"
fi

# Read-only PlugY.ini check in release
check_plugy_ini "$RELEASE_DIR/PlugY.ini" "release/" 1

# 4e) Two-way newest-wins save sync (no --delete)
if [[ $DRY_RUN -eq 1 ]]; then
  say "[dry-run] rsync -au '$GAME_DIR/save/' -> '$RELEASE_DIR/save/'"
  say "[dry-run] rsync -au '$RELEASE_DIR/save/' -> '$GAME_DIR/save/'"
else
  mkdir -p "$GAME_DIR/save" "$RELEASE_DIR/save"
  rsync -au "$GAME_DIR/save/" "$RELEASE_DIR/save/"
  rsync -au "$RELEASE_DIR/save/" "$GAME_DIR/save/"
  say "synced: saves (two-way newest-wins)"
fi

if [[ $DRY_RUN -eq 1 ]]; then
  say "done (dry-run)"
else
  say "done"
fi
