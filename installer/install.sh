#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"

GAME_DIR=""
MODE="copy"
TARGET_DIR=""
DRY_RUN=0
FORCE=0
ASSUME_YES=0

usage() {
  cat <<'EOF'
usage: install.sh [options]

Install the Diablo II: Lord of Destruction 1.13c Magicka Mod.

Options:
  --game-dir <dir>    Diablo II 1.13c game directory (prompted if omitted)
  --mode <mode>       copy (default) or in-place
  --target-dir <dir>  Destination for copy mode (default: sibling
                      "Diablo II - Magicka" directory next to the game)
  --dry-run           Show planned actions without modifying files
  --force             Continue even if D2Client.dll is not version 1.13c
  --yes, -y           Assume yes for confirmation prompts
  -h, --help          Show this help and exit
EOF
}

say() { printf '%s\n' "$*"; }
warn() { printf 'warning: %s\n' "$*" >&2; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

while (($# > 0)); do
  case "$1" in
    --game-dir)
      (($# >= 2)) || die "--game-dir requires a value"
      GAME_DIR="$2"; shift 2 ;;
    --game-dir=*) GAME_DIR="${1#*=}"; shift ;;
    --mode)
      (($# >= 2)) || die "--mode requires a value"
      MODE="$2"; shift 2 ;;
    --mode=*) MODE="${1#*=}"; shift ;;
    --target-dir)
      (($# >= 2)) || die "--target-dir requires a value"
      TARGET_DIR="$2"; shift 2 ;;
    --target-dir=*) TARGET_DIR="${1#*=}"; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    --force) FORCE=1; shift ;;
    --yes|-y) ASSUME_YES=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) die "unknown argument: $1 (use --help)" ;;
  esac
done

MODE="${MODE,,}"
case "$MODE" in
  copy|in-place) ;;
  *) die "invalid --mode '$MODE' (expected copy or in-place)" ;;
esac

find_ci() {
  local dir="$1" name="$2" f b
  local want
  if [[ -z "$dir" || -z "$name" || ! -d "$dir" ]]; then
    return 1
  fi
  want="$(printf '%s' "$name" | tr '[:upper:]' '[:lower:]')"
  for f in "$dir"/*; do
    if [[ -f "$f" ]]; then
      b="$(basename -- "$f")"
      b="$(printf '%s' "$b" | tr '[:upper:]' '[:lower:]')"
      if [[ "$b" == "$want" ]]; then
        printf '%s\n' "$f"
        return 0
      fi
    fi
  done
  return 1
}

copy_file() {
  local src="$1" dst="$2" mode="${3:-}"
  if ((DRY_RUN)); then
    say "[dry-run] install${mode:+ -m $mode} '$src' -> '$dst'"
    return 0
  fi
  mkdir -p -- "$(dirname -- "$dst")"
  if [[ -n "$mode" ]]; then
    install -m "$mode" -- "$src" "$dst"
  elif ! cp --reflink=auto -p -- "$src" "$dst" 2>/dev/null; then
    cp -p -- "$src" "$dst"
  fi
}

copy_tree() {
  local src="$1" dst="$2"
  [[ -d "$src" ]] || return 0
  if ((DRY_RUN)); then
    say "[dry-run] copy tree '$src/' -> '$dst/'"
    return 0
  fi
  mkdir -p -- "$dst"
  if ! cp -a --reflink=auto -- "$src/." "$dst/" 2>/dev/null; then
    cp -a -- "$src/." "$dst/"
  fi
}

purge_bins() {
  local target="$1"
  local excel="$target/data/global/excel"
  [[ -d "$excel" ]] || return 0
  local bins=()
  while IFS= read -r -d '' b; do
    bins+=("$b")
  done < <(find "$excel" -maxdepth 1 -type f -iname '*.bin' -print0 2>/dev/null)
  local b
  for b in "${bins[@]}"; do
    if ((DRY_RUN)); then
      say "[dry-run] remove '$b'"
    else
      rm -f -- "$b"
    fi
  done
}
SRC_ROOT="$SCRIPT_DIR"

confirm() {
  local prompt="$1" ans
  if ((ASSUME_YES)); then
    return 0
  fi
  if [[ ! -t 0 ]]; then
    return 1
  fi
  read -r -p "$prompt [y/N] " ans || return 1
  [[ "$ans" =~ ^[Yy]([Ee][Ss])?$ ]]
}

expand_tilde() {
  local p="$1"
  if [[ "$p" == "~" || "$p" == "~/"* ]]; then
    p="$HOME${p#\~}"
  fi
  printf '%s\n' "$p"
}

canon_path() {
  local p parent parent_resolved base
  p="$(expand_tilde "$1")"
  if command -v realpath >/dev/null 2>&1 && realpath -m -- "$p" 2>/dev/null; then
    return 0
  fi
  if command -v python3 >/dev/null 2>&1; then
    python3 -c 'import os, sys; print(os.path.realpath(os.path.abspath(sys.argv[1])))' "$p"
    return 0
  fi
  if [[ -e "$p" ]] && parent_resolved="$(cd -- "$p" 2>/dev/null && pwd -P)"; then
    printf '%s\n' "$parent_resolved"
    return 0
  fi
  base="$(basename -- "$p")"
  parent="$(dirname -- "$p")"
  if parent_resolved="$(cd -- "$parent" 2>/dev/null && pwd -P)"; then
    if [[ "$parent_resolved" == "/" ]]; then
      printf '/%s\n' "$base"
    else
      printf '%s/%s\n' "$parent_resolved" "$base"
    fi
    return 0
  fi
  printf '%s\n' "$p"
}

paths_overlap() {
  local a="${1%/}" b="${2%/}"
  [[ -n "$a" ]] || a="/"
  [[ -n "$b" ]] || b="/"
  [[ "$a" == "$b" || "$a" == "$b"/* || "$b" == "$a"/* ]]
}

find_source() {
  local c
  for c in "$@"; do
    if [[ -f "$c" ]]; then
      printf '%s\n' "$c"
      return 0
    fi
  done
  return 1
}

SRC_DLL="$SRC_ROOT/MagickaMod.dll"
SRC_DATA="$SRC_ROOT/data"
if [[ ! -f "$SRC_DLL" ]]; then
  die "MagickaMod.dll not found next to installer: $SRC_DLL"
fi
if [[ ! -f "$SRC_DATA/global/excel/Missiles.txt" ]]; then
  die "data/global/excel/Missiles.txt not found next to installer: $SRC_DATA/global/excel/Missiles.txt"
fi

PLAY_SH="$(find_source "$SRC_ROOT/play.sh" "$SRC_ROOT/scripts/play.sh" || true)"
PLAY_BAT="$(find_source "$SRC_ROOT/Play.bat" "$SRC_ROOT/scripts/Play.bat" || true)"
ICON_PNG="$(find_source "$SRC_ROOT/icon.png" "$SRC_ROOT/assets_d2/icon.png" || true)"

if [[ -z "$GAME_DIR" ]]; then
  if [[ ! -t 0 ]]; then
    die "game directory not specified (use --game-dir)"
  fi
  read -r -p "Diablo II 1.13c game directory: " GAME_DIR
fi
[[ -n "$GAME_DIR" ]] || die "game directory is required"
GAME_DIR="$(expand_tilde "$GAME_DIR")"
if [[ ! -d "$GAME_DIR" ]]; then
  die "game directory not found: $GAME_DIR"
fi
GAME_DIR="$(cd -- "$GAME_DIR" && pwd -P)"

for req in Game.exe D2Client.dll; do
  if ! find_ci "$GAME_DIR" "$req" >/dev/null; then
    die "missing required game file: $req in $GAME_DIR"
  fi
done
for req in d2exp.mpq Patch_D2.mpq; do
  if ! find_ci "$GAME_DIR" "$req" >/dev/null; then
    die "missing required game file: $req in $GAME_DIR"
  fi
done

D2CLIENT_DLL="$(find_ci "$GAME_DIR" "D2Client.dll")"
if ! command -v python3 >/dev/null 2>&1; then
  warn "python3 not available; skipping D2Client.dll 1.13c version check"
else
  if ! python3 - "$D2CLIENT_DLL" <<'PY'
import sys
data = open(sys.argv[1], "rb").read()
needles = ("1, 0, 13, 60", "1.0.13.60", "1,0,13,60")
for text in needles:
    if data.find(text.encode("utf-16le")) != -1 or data.find(text.encode("ascii")) != -1:
        sys.exit(0)
sys.exit(1)
PY
  then
    warn "D2Client.dll does not report version 1.13c (expected FileVersion '1, 0, 13, 60' / '1.0.13.60')"
    if (( !FORCE )); then
      if ! confirm "Continue anyway?"; then
        die "aborted because D2Client.dll is not 1.13c (use --force to override)"
      fi
    fi
  fi
fi

patch_plugy_ini() {
  local ini="$1" mode="$2" tmp dll2_present=0
  [[ -f "$ini" ]] || return 0
  if ((DRY_RUN)); then
    say "[dry-run] patch '$ini' (${mode})"
    return 0
  fi
  if grep -qiE '^[[:space:]]*dlltoload[0-9]+[[:space:]]*=.*magickamod\.dll' "$ini" 2>/dev/null; then
    dll2_present=1
  fi
  if ! tmp="$(mktemp "${ini}.tmp.XXXXXX")"; then
    warn "failed to create temporary file for $ini"
    return 1
  fi
  if ! awk -v mode="$mode" -v already="$dll2_present" '
    function trim(s) { gsub(/^[ \t]+|[ \t]+$/, "", s); return s }
    function has_tok(val, target,   n, i, arr, t) {
      n = split(tolower(val), arr, /[ \t]+/)
      for (i = 1; i <= n; i++) {
        if (arr[i] == target) return 1
      }
      return 0
    }
    function has_magicka(val,   n, i, arr, tok) {
      n = split(val, arr, "|")
      for (i = 1; i <= n; i++) {
        tok = trim(arr[i])
        gsub(/^"|"$/, "", tok)
        if (index(tolower(tok), "magickamod.dll") > 0) return 1
      }
      return 0
    }
    function flush_section() {
      if (sec == "GENERAL" && !found_dll) {
        printf "DllToLoad=MagickaMod.dll%s\n", file_cr
        found_dll = 1
      } else if (sec == "LAUNCHING" && !found_param) {
        printf "Param=-direct -txt%s\n", file_cr
        found_param = 1
      } else if (sec == "SAVEPATH" && mode == "copy") {
        if (!found_act) {
          printf "ActiveSavePathChange=1%s\n", file_cr
          found_act = 1
        }
        if (!found_path) {
          printf "SavePath=save\\%s\n", file_cr
          found_path = 1
        }
      }
    }
    BEGIN {
      sec = ""
      have_cr = 0
      file_cr = ""
      eol = "\n"
      found_dll = already + 0; found_param = 0; found_act = 0; found_path = 0
      seen_general = 0; seen_launching = 0; seen_savepath = 0
    }
    {
      line = $0
      cr = (line ~ /\r$/) ? "\r" : ""
      sub(/\r$/, "", line)
      if (NR == 1) {
        sub(/^\357\273\277/, "", line)
        file_cr = (cr == "\r") ? "\r" : ""
        eol = (file_cr == "\r") ? "\r\n" : "\n"
      }
      t = trim(line)
      if (t ~ /^\[.*\]$/) {
        flush_section()
        low = tolower(t)
        sec = ""
        if (low == "[general]") {
          sec = "GENERAL"; found_dll = already + 0; seen_general = 1
        } else if (low == "[launching]") {
          sec = "LAUNCHING"; found_param = 0; seen_launching = 1
        } else if (low == "[savepath]") {
          sec = "SAVEPATH"; found_act = 0; found_path = 0; seen_savepath = 1
        }
        printf "%s%s\n", line, cr
        next
      }
      if (sec == "GENERAL" && tolower(line) ~ /^[ \t]*dlltoload[0-9]*[ \t]*=/) {
        orig = line
        val = line
        sub(/^[ \t]*[^=]*=[ \t]*/, "", val)
        val = trim(val)
        if (has_magicka(val)) {
          found_dll = 1
          printf "%s%s\n", orig, cr
        } else if (tolower(line) ~ /^[ \t]*dlltoload[0-9]+[ \t]*=/) {
          printf "%s%s\n", orig, cr
        } else if (!found_dll) {
          found_dll = 1
          newval = (val == "" ? "MagickaMod.dll" : val "|MagickaMod.dll")
          printf "DllToLoad=%s%s\n", newval, cr
        } else {
          printf "%s%s\n", orig, cr
        }
        next
      }
      if (sec == "LAUNCHING" && tolower(line) ~ /^[ \t]*param[ \t]*=/) {
        if (!found_param) {
          orig = line
          val = line
          sub(/^[ \t]*[^=]*=[ \t]*/, "", val)
          val = trim(val)
          found_param = 1
          need_d = !has_tok(val, "-direct")
          need_t = !has_tok(val, "-txt")
          if (need_d || need_t) {
            newval = val
            if (need_d) newval = (newval == "" ? "-direct" : newval " -direct")
            if (need_t) newval = (newval == "" ? "-txt" : newval " -txt")
            printf "Param=%s%s\n", newval, cr
          } else {
            printf "%s%s\n", orig, cr
          }
        } else {
          printf "%s%s\n", line, cr
        }
        next
      }
      if (mode == "copy" && sec == "SAVEPATH" && tolower(line) ~ /^[ \t]*activesavepathchange[ \t]*=/) {
        if (!found_act) {
          printf "ActiveSavePathChange=1%s\n", cr
          found_act = 1
        } else {
          printf "%s%s\n", line, cr
        }
        next
      }
      if (mode == "copy" && sec == "SAVEPATH" && tolower(line) ~ /^[ \t]*savepath[ \t]*=/) {
        if (!found_path) {
          printf "SavePath=save\\%s\n", cr
          found_path = 1
        } else {
          printf "%s%s\n", line, cr
        }
        next
      }
      printf "%s%s\n", line, cr
    }
    END {
      flush_section()
      if (!seen_general) {
        printf "%s[GENERAL]%sDllToLoad=MagickaMod.dll%s", eol, eol, eol
      }
      if (!seen_launching) {
        printf "%s[LAUNCHING]%sParam=-direct -txt%s", eol, eol, eol
      }
      if (mode == "copy" && !seen_savepath) {
        printf "%s[SAVEPATH]%sActiveSavePathChange=1%sSavePath=save\\%s", eol, eol, eol, eol
      }
    }
  ' "$ini" > "$tmp"; then
    rm -f -- "$tmp"
    warn "failed to patch $ini"
    return 1
  fi
  if cmp -s -- "$tmp" "$ini"; then
    rm -f -- "$tmp"
  else
    mv -f -- "$tmp" "$ini"
    say "patched: $ini"
  fi
}

print_plugy_note() {
  local target="$1"
  warn "PlugY 14.03 was not found in '$target' (PlugY.exe / PlugY.ini missing)."
  say "  Mod files were installed, but PlugY 14.03 is required to load MagickaMod.dll."
  say "  Download PlugY 14.03 from: https://github.com/haxifix/PlugY/releases"
  say "  Extract it into '$target', then run this installer again or edit PlugY.ini:"
  say "    [GENERAL]"
  say "    DllToLoad=MagickaMod.dll"
  say "    [LAUNCHING]"
  say "    Param=-3dfx -direct -txt"
}

install_release_files() {
  local target="$1"
  copy_file "$SRC_DLL" "$target/MagickaMod.dll"
  copy_tree "$SRC_DATA" "$target/data"
  if [[ -n "$PLAY_SH" ]]; then
    copy_file "$PLAY_SH" "$target/play.sh" 0755
  else
    warn "play.sh not found in release; skipping"
  fi
  if [[ -n "$PLAY_BAT" ]]; then
    copy_file "$PLAY_BAT" "$target/Play.bat" 0644
  else
    warn "Play.bat not found in release; skipping"
  fi
  if [[ -n "$ICON_PNG" ]]; then
    copy_file "$ICON_PNG" "$target/icon.png" 0644
  else
    warn "icon.png not found in release; skipping"
  fi
  purge_bins "$target"
}

install_copy_mode() {
  local target canon_game canon_target canon_src d src_file name lname plugy_ini check_dir
  if [[ -z "$TARGET_DIR" ]]; then
    TARGET_DIR="$(dirname -- "$GAME_DIR")/Diablo II - Magicka"
  fi
  canon_game="$(canon_path "$GAME_DIR")"
  canon_target="$(canon_path "$TARGET_DIR")"
  canon_src="$(canon_path "$SRC_ROOT")"
  if [[ "$canon_target" == "$canon_game" ]]; then
    die "copy target must not be the game directory (use --mode in-place)"
  fi
  if paths_overlap "$canon_target" "$canon_game"; then
    die "copy target overlaps game directory: $canon_target"
  fi
  if paths_overlap "$canon_target" "$canon_src"; then
    die "copy target overlaps installer source directory: $canon_target"
  fi
  if paths_overlap "$canon_game" "$canon_src"; then
    die "game directory overlaps installer source directory: $GAME_DIR"
  fi
  target="$canon_target"
  TARGET_DIR="$target"

  say "mode: copy"
  say "source: $SRC_ROOT"
  say "game: $GAME_DIR"
  say "target: $target"

  if ((DRY_RUN)); then
    say "[dry-run] create '$target'"
  else
    mkdir -p -- "$target"
  fi

  for src_file in "$GAME_DIR"/*; do
    [[ -f "$src_file" ]] || continue
    name="$(basename -- "$src_file")"
    lname="${name,,}"
    case "$lname" in
      magickamod.dll|*.log|*.dmp) continue ;;
      plugy.ini|d2gl.ini|d2fps.ini|sgd2freeresolution.json|default.key)
        if find_ci "$target" "$name" >/dev/null; then
          continue
        fi
        copy_file "$src_file" "$target/$name"
        ;;
      *.exe|*.dll|*.mpq|*.lng|*.ini|*.json|*.key)
        copy_file "$src_file" "$target/$name"
        ;;
    esac
  done

  for d in PlugY data/assets data/local data/SGD2FreeResolution data/shaders; do
    if [[ -d "$GAME_DIR/$d" ]]; then
      copy_tree "$GAME_DIR/$d" "$target/$d"
    fi
  done

  install_release_files "$target"

  plugy_ini="$(find_ci "$target" "PlugY.ini" || true)"
  if [[ -n "$plugy_ini" ]]; then
    patch_plugy_ini "$plugy_ini" "copy"
  fi

  check_dir="$target"
  if [[ ! -d "$check_dir" ]]; then
    check_dir="$GAME_DIR"
  fi
  if ! find_ci "$check_dir" "PlugY.exe" >/dev/null || ! find_ci "$check_dir" "PlugY.ini" >/dev/null; then
    print_plugy_note "$target"
  fi

  say "done: installed Mod in copy mode -> $target"
}

backup_in_place_file() {
  local target="$1" backup="$2" rel="$3" src dst
  src="$target/$rel"
  dst="$backup/$rel"
  [[ -f "$src" ]] || return 0
  if [[ -f "$dst" ]]; then
    return 0
  fi
  if ((DRY_RUN)); then
    say "[dry-run] backup '$src' -> '$dst'"
    return 0
  fi
  mkdir -p -- "$(dirname -- "$dst")"
  cp -p -- "$src" "$dst"
}

backup_in_place_tree() {
  local target="$1" backup="$2" rel="$3" src dst
  src="$target/$rel"
  dst="$backup/$rel"
  [[ -d "$src" ]] || return 0
  if [[ -d "$dst" ]]; then
    return 0
  fi
  if ((DRY_RUN)); then
    say "[dry-run] backup tree '$src/' -> '$dst/'"
    return 0
  fi
  mkdir -p -- "$(dirname -- "$dst")"
  if ! cp -a --reflink=auto -- "$src" "$dst" 2>/dev/null; then
    cp -a -- "$src" "$dst"
  fi
}

write_uninstall_sh() {
  local target="$1" out="$target/uninstall_magicka.sh"
  if ((DRY_RUN)); then
    say "[dry-run] write '$out' (0755)"
    return 0
  fi
  cat > "$out" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
BAK="$ROOT/.magicka_backup"
if [[ -d "$BAK" ]]; then
  if [[ -d "$BAK/data/global/CHARS" ]]; then
    rm -rf -- "$ROOT/data/global/CHARS"
  fi
  cp -a -- "$BAK/." "$ROOT/"
fi
if [[ ! -f "$BAK/MagickaMod.dll" ]]; then
  rm -f -- "$ROOT/MagickaMod.dll"
fi
if [[ ! -f "$BAK/Play.bat" ]]; then
  rm -f -- "$ROOT/Play.bat"
fi
if [[ ! -f "$BAK/play.sh" ]]; then
  rm -f -- "$ROOT/play.sh"
fi
if [[ ! -f "$BAK/icon.png" ]]; then
  rm -f -- "$ROOT/icon.png"
fi
for rel in \
  data/global/AnimData.d2 \
  data/global/excel/CharStats.txt \
  data/global/excel/Missiles.txt \
  data/global/excel/MonStats.txt \
  data/global/excel/Sounds.txt \
  data/global/excel/States.txt; do
  if [[ ! -f "$BAK/$rel" ]]; then
    rm -f -- "$ROOT/$rel"
  fi
done
if [[ ! -d "$BAK/data/global/CHARS" ]]; then
  rm -rf -- "$ROOT/data/global/CHARS"
fi
rm -rf -- \
  "$ROOT/data/global/missiles/magicka" \
  "$ROOT/data/global/sfx/magicka" \
  "$ROOT/data/global/ui/magicka"
if [[ -d "$ROOT/data/global/excel" ]]; then
  find "$ROOT/data/global/excel" -maxdepth 1 -type f -iname '*.bin' -delete 2>/dev/null || true
fi
if [[ -d "$BAK" ]]; then
  rm -rf -- "$BAK"
fi
printf 'Magicka Mod uninstalled from %s\n' "$ROOT"
EOF
  chmod 0755 -- "$out"
  say "created: $out"
}

install_in_place_mode() {
  local target="$GAME_DIR"
  local backup="$target/.magicka_backup"
  local f rel plugy_ini plugy_ini_rel canon_src
  local txts=()

  canon_src="$(canon_path "$SRC_ROOT")"
  if paths_overlap "$target" "$canon_src"; then
    die "in-place target overlaps installer source directory: $target"
  fi

  say "mode: in-place"
  say "source: $SRC_ROOT"
  say "target: $target"

  plugy_ini="$(find_ci "$target" "PlugY.ini" || true)"
  plugy_ini_rel=""
  if [[ -n "$plugy_ini" ]]; then
    plugy_ini_rel="${plugy_ini#"$target"/}"
  fi

  if [[ -f "$backup/.initialized" ]]; then
    say "existing backup found; skipping new backups"
  else
    if [[ -n "$plugy_ini_rel" ]]; then
      backup_in_place_file "$target" "$backup" "$plugy_ini_rel"
    fi
    backup_in_place_file "$target" "$backup" "MagickaMod.dll"
    backup_in_place_file "$target" "$backup" "Play.bat"
    backup_in_place_file "$target" "$backup" "play.sh"
    backup_in_place_file "$target" "$backup" "icon.png"
    backup_in_place_file "$target" "$backup" "data/global/AnimData.d2"
    backup_in_place_tree "$target" "$backup" "data/global/CHARS"
    if [[ -d "$target/data/global/excel" ]]; then
      while IFS= read -r -d '' f; do
        txts+=("$f")
      done < <(find "$target/data/global/excel" -maxdepth 1 -type f -iname '*.txt' -print0 2>/dev/null)
    fi
    if (( ${#txts[@]} > 0 )); then
      for f in "${txts[@]}"; do
        rel="${f#"$target"/}"
        backup_in_place_file "$target" "$backup" "$rel"
      done
    fi
    if ((DRY_RUN)); then
      say "[dry-run] touch '$backup/.initialized'"
    else
      mkdir -p -- "$backup"
      : > "$backup/.initialized"
    fi
  fi

  install_release_files "$target"

  plugy_ini="$(find_ci "$target" "PlugY.ini" || true)"
  if [[ -n "$plugy_ini" ]]; then
    patch_plugy_ini "$plugy_ini" "in-place"
  fi
  if ! find_ci "$target" "PlugY.exe" >/dev/null || ! find_ci "$target" "PlugY.ini" >/dev/null; then
    print_plugy_note "$target"
  fi

  write_uninstall_sh "$target"

  say "done: installed Mod in-place -> $target"
}

if [[ "$MODE" == "copy" ]]; then
  install_copy_mode
else
  install_in_place_mode
fi
