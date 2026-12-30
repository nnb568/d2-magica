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
  local p="$1" q='' i c
  if [[ "$p" =~ [[:cntrl:]] ]]; then
    return 1
  fi
  while [[ "$p" == */ ]]; do
    p="${p%/}"
  done
  p="${p#/}"
  for ((i = 0; i < ${#p}; i++)); do
    c="${p:i:1}"
    if [[ "$c" == "/" || "$c" == "\\" ]]; then
      q+='\\'
    elif [[ "$c" == '"' ]]; then
      q+='\"'
    else
      q+="$c"
    fi
  done
  printf '%s%s' 'Z:\\' "$q"
}

patch_user_reg() {
  local reg="$1" dir="$2"
  [[ -f "$reg" ]] || return 0
  local install win_prog win_save tmp
  if ! install="$(win_escape "$dir")"; then
    warn "invalid path (control characters): $dir"
    return 0
  fi
  win_prog="${install}"'\\Diablo II.exe'
  win_save="${install}"'\\save\\'
  if [[ $DRY_RUN -eq 1 ]]; then
    say "[dry-run] patch registry paths in '$reg' -> '$dir'"
    return 0
  fi
  if ! tmp="$(mktemp "${reg}.tmp.XXXXXX" 2>/dev/null)"; then
    warn "failed to create temp file for $reg"
    return 0
  fi
  if ! REG_INSTALL="$install" REG_PROGRAM="$win_prog" REG_SAVE="$win_save" LC_ALL=C awk '
    BEGIN { in_sec = 0; n = 0 }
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
        ll = tolower(line)
        if (line ~ /^[[:space:]]*\[/) {
          flush()
          if (ll ~ /^\[software\\\\blizzard entertainment\\\\diablo ii\]/) {
            in_sec = 1; seen_i = 0; seen_p = 0; seen_s = 0
          }
          printf "%s%s\n", line, eol
          continue
        }
        if (in_sec) {
          if (ll ~ /^[[:space:]]*"installpath"[[:space:]]*=/) {
            printf "\"InstallPath\"=\"%s\"%s\n", ENVIRON["REG_INSTALL"], eol
            seen_i = 1; continue
          }
          if (ll ~ /^[[:space:]]*"program"[[:space:]]*=/) {
            printf "\"Program\"=\"%s\"%s\n", ENVIRON["REG_PROGRAM"], eol
            seen_p = 1; continue
          }
          if (ll ~ /^[[:space:]]*"save path"[[:space:]]*=/) {
            printf "\"Save Path\"=\"%s\"%s\n", ENVIRON["REG_SAVE"], eol
            seen_s = 1; continue
          }
        }
        printf "%s%s\n", line, eol
      }
      flush()
    }
  ' < "$reg" > "$tmp"; then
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
  LC_ALL=C awk '
    function trim(s) {
      sub(/^[[:space:]]+/, "", s)
      sub(/[[:space:]]+$/, "", s)
      return s
    }
    function has_flag(val, flag,   n, a, i, t) {
      n = split(val, a, /[[:space:]]+/)
      for (i = 1; i <= n; i++) {
        t = tolower(a[i])
        if (t == flag) return 1
      }
      return 0
    }
    function append_flags(val,   add) {
      add = ""
      if (!has_flag(val, "-3dfx")) add = add " -3dfx"
      if (!has_flag(val, "-direct")) add = add " -direct"
      if (!has_flag(val, "-txt")) add = add " -txt"
      if (add == "") return val
      val = trim(val)
      if (val == "") return substr(add, 2)
      return val add
    }
    function has_magicka(val,   n, a, i, t) {
      n = split(val, a, "|")
      for (i = 1; i <= n; i++) {
        t = trim(a[i])
        sub(/^"/, "", t)
        sub(/"$/, "", t)
        t = trim(t)
        if (tolower(t) == "magickamod.dll") return 1
      }
      return 0
    }
    function append_dll(val) {
      val = trim(val)
      if (val == "") return "MagickaMod.dll"
      if (val ~ /\|$/) return val "MagickaMod.dll"
      return val "|MagickaMod.dll"
    }
    function flush() {
      if (sec == "LAUNCHING") {
        if (!has_param) printf "Param=-3dfx -direct -txt%s\n", crlf
      } else if (sec == "GENERAL") {
        if (!dll_present && !has_dllto && !added_dll) printf "DllToLoad=MagickaMod.dll%s\n", crlf
      } else if (sec == "SAVEPATH") {
        if (!has_act) printf "ActiveSavePathChange=1%s\n", crlf
        if (!has_path) printf "SavePath=save\\%s\n", crlf
      }
      sec = ""
    }
    BEGIN {
      BOM = "\357\273\277"
      n = 0
      seen_launching = 0; seen_general = 0; seen_savepath = 0
      has_param = 0; has_dllto = 0; dll_present = 0
      has_act = 0; has_path = 0
      sec = ""
    }
    {
      raw = $0
      has_cr = (raw ~ /\r$/)
      sub(/\r$/, "", raw)
      b = ""
      if (NR == 1 && substr(raw, 1, 3) == BOM) {
        b = BOM
        raw = substr(raw, 4)
      }
      n++
      line[n] = raw
      bom[n] = b
      cr[n] = has_cr
    }
    END {
      crlf = (n > 0 && cr[1]) ? "\r" : ""
      for (i = 1; i <= n; i++) {
        l = line[i]
        ll = tolower(l)
        if (ll ~ /^[[:space:]]*\[/) {
          if (ll ~ /^[[:space:]]*\[launching\][[:space:]]*$/) { sec = "LAUNCHING"; seen_launching = 1 }
          else if (ll ~ /^[[:space:]]*\[general\][[:space:]]*$/) { sec = "GENERAL"; seen_general = 1 }
          else if (ll ~ /^[[:space:]]*\[savepath\][[:space:]]*$/) { sec = "SAVEPATH"; seen_savepath = 1 }
          else sec = ""
          continue
        }
        if (sec == "LAUNCHING" && ll ~ /^[[:space:]]*param[[:space:]]*=/) {
          has_param = 1
        } else if (sec == "GENERAL") {
          if (ll ~ /^[[:space:]]*dlltoload[[:space:]]*=/) {
            has_dllto = 1
            v = l; sub(/^[^=]*=/, "", v)
            if (has_magicka(v)) dll_present = 1
          } else if (ll ~ /^[[:space:]]*dlltoload2[[:space:]]*=/) {
            v = l; sub(/^[^=]*=/, "", v)
            if (has_magicka(v)) dll_present = 1
          }
        } else if (sec == "SAVEPATH") {
          if (ll ~ /^[[:space:]]*activesavepathchange[[:space:]]*=/) has_act = 1
          else if (ll ~ /^[[:space:]]*savepath[[:space:]]*=/) has_path = 1
        }
      }
      sec = ""
      added_dll = 0
      for (i = 1; i <= n; i++) {
        l = line[i]
        ll = tolower(l)
        eol = cr[i] ? "\r" : ""
        if (ll ~ /^[[:space:]]*\[/) {
          flush()
          if (ll ~ /^[[:space:]]*\[launching\][[:space:]]*$/) sec = "LAUNCHING"
          else if (ll ~ /^[[:space:]]*\[general\][[:space:]]*$/) sec = "GENERAL"
          else if (ll ~ /^[[:space:]]*\[savepath\][[:space:]]*$/) sec = "SAVEPATH"
          else sec = ""
          printf "%s%s%s\n", bom[i], l, eol
          continue
        }
        if (sec == "LAUNCHING" && ll ~ /^[[:space:]]*param[[:space:]]*=/) {
          v = l; sub(/^[^=]*=/, "", v)
          l = substr(l, 1, index(l, "=")) append_flags(v)
        } else if (sec == "GENERAL" && !dll_present && !added_dll && ll ~ /^[[:space:]]*dlltoload[[:space:]]*=/) {
          v = l; sub(/^[^=]*=/, "", v)
          l = substr(l, 1, index(l, "=")) append_dll(v)
          added_dll = 1
        } else if (sec == "SAVEPATH" && ll ~ /^[[:space:]]*activesavepathchange[[:space:]]*=/) {
          l = substr(l, 1, index(l, "=")) "1"
        } else if (sec == "SAVEPATH" && ll ~ /^[[:space:]]*savepath[[:space:]]*=/) {
          l = substr(l, 1, index(l, "=")) "save\\"
        }
        printf "%s%s%s\n", bom[i], l, eol
      }
      flush()
      if (!seen_launching) {
        printf "[LAUNCHING]%s\n", crlf
        printf "Param=-3dfx -direct -txt%s\n", crlf
      }
      if (!seen_general) {
        printf "[GENERAL]%s\n", crlf
        printf "DllToLoad=MagickaMod.dll%s\n", crlf
      }
      if (!seen_savepath) {
        printf "[SAVEPATH]%s\n", crlf
        printf "ActiveSavePathChange=1%s\n", crlf
        printf "SavePath=save\\%s\n", crlf
      }
    }
  ' < "$src" > "$dst"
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
  if ! LC_ALL=C awk '
    BEGIN { BOM = "\357\273\277" }
    function trim(s) {
      sub(/^[[:space:]]+/, "", s)
      sub(/[[:space:]]+$/, "", s)
      return s
    }
    {
      line = $0
      sub(/\r$/, "", line)
      if (NR == 1 && substr(line, 1, 3) == BOM) line = substr(line, 4)
      ll = tolower(line)
      if (ll ~ /^[[:space:]]*\[/) {
        in_general = (ll ~ /^[[:space:]]*\[general\][[:space:]]*$/)
        next
      }
      if (in_general && ll ~ /^[[:space:]]*dlltoload2?[[:space:]]*=/) {
        val = line
        sub(/^[^=]*=/, "", val)
        n = split(val, a, "|")
        for (i = 1; i <= n; i++) {
          t = trim(a[i])
          sub(/^"/, "", t)
          sub(/"$/, "", t)
          t = trim(t)
          if (tolower(t) == "magickamod.dll") found = 1
        }
      }
    }
    END { exit(found ? 0 : 1) }
  ' < "$ini"; then
    warn "${label}PlugY.ini: set 'DllToLoad=MagickaMod.dll' under [GENERAL] (file left untouched)"
  fi
  if [[ "$check_param" == "1" ]] && ! LC_ALL=C awk '
    BEGIN { BOM = "\357\273\277" }
    {
      line = $0
      sub(/\r$/, "", line)
      if (NR == 1 && substr(line, 1, 3) == BOM) line = substr(line, 4)
      ll = tolower(line)
      if (ll ~ /^[[:space:]]*\[/) {
        in_l = (ll ~ /^[[:space:]]*\[launching\][[:space:]]*$/)
        next
      }
      if (in_l && ll ~ /^[[:space:]]*param[[:space:]]*=/) {
        val = line
        sub(/^[^=]*=/, "", val)
        n = split(val, a, /[[:space:]]+/)
        for (i = 1; i <= n; i++) {
          t = tolower(a[i])
          if (t == "-direct") d = 1
          if (t == "-txt") x = 1
        }
      }
    }
    END { exit(d && x ? 0 : 1) }
  ' < "$ini"; then
    warn "${label}PlugY.ini: add '-direct' and '-txt' to Param under [LAUNCHING] (file left untouched)"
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

  shopt -s nullglob
  local src_txt=("$SRC_EXCEL"/*.txt)
  shopt -u nullglob
  if (( ${#src_txt[@]} )); then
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
    if [[ ! -f "$ROOT/build/CMakeCache.txt" ]] || ! grep -q '^CMAKE_BUILD_TYPE:STRING=Release$' "$ROOT/build/CMakeCache.txt"; then
      say "[dry-run] cmake -S '$ROOT' -B '$ROOT/build' -DCMAKE_TOOLCHAIN_FILE='$ROOT/cmake/mingw32-toolchain.cmake' -DCMAKE_BUILD_TYPE=Release"
    fi
    say "[dry-run] cmake --build '$ROOT/build' -j$(nproc)"
  else
    say "building: build/MagickaMod.dll"
    if [[ ! -f "$ROOT/build/CMakeCache.txt" ]] || ! grep -q '^CMAKE_BUILD_TYPE:STRING=Release$' "$ROOT/build/CMakeCache.txt"; then
      cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw32-toolchain.cmake" -DCMAKE_BUILD_TYPE=Release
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
if [[ "$RELEASE_REAL" == "$GAME_REAL" || "$RELEASE_REAL" == "$GAME_REAL"/* || "$GAME_REAL" == "$RELEASE_REAL"/* ]]; then
  echo "error: release directory must not overlap the dev game directory ($GAME_DIR)" >&2
  exit 1
fi
RELEASE_DIR="$RELEASE_REAL"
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
      if tmp="$(mktemp "$RELEASE_DIR/PlugY.ini.tmp.XXXXXX" 2>/dev/null)"; then
        if patch_plugy_ini "$GAME_DIR/PlugY.ini" "$tmp"; then
          mv -f "$tmp" "$RELEASE_DIR/PlugY.ini"
          say "seeded: release/PlugY.ini (patched)"
        else
          rm -f "$tmp"
          warn "failed to patch $GAME_DIR/PlugY.ini"
        fi
      else
        warn "failed to create temp file for PlugY.ini"
      fi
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
