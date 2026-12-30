#!/usr/bin/env bash
set -euo pipefail

GAME_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if [[ "$GAME_DIR" =~ [[:cntrl:]] ]]; then
  printf 'error: game directory path contains control characters\n' >&2
  exit 1
fi

usage() {
  cat <<'EOF'
usage: play.sh [-h|--help] [--install-desktop] [--no-desktop] [--] [PlugY args...]

Launch Diablo II: Magicka via Wine from this directory.
  -h, --help         show this help and exit
  --install-desktop  install/update the desktop shortcut and exit
  --no-desktop       skip desktop shortcut installation
  --                 forward all remaining arguments to PlugY.exe
EOF
}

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
    printf 'warning: invalid path in %s\n' "$reg" >&2
    return 0
  fi
  win_prog="${install}"'\\Diablo II.exe'
  win_save="${install}"'\\save\\'
  if ! tmp="$(mktemp "${reg}.tmp.XXXXXX" 2>/dev/null)"; then
    printf 'warning: failed to create temp file for %s\n' "$reg" >&2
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
    printf 'warning: failed to update %s\n' "$reg" >&2
    return 0
  fi
  if cmp -s "$tmp" "$reg"; then
    rm -f "$tmp"
  else
    mv -f "$tmp" "$reg"
  fi
}

desktop_escape_path() {
  local s="$1" out='' i c
  for ((i = 0; i < ${#s}; i++)); do
    c="${s:i:1}"
    if [[ "$c" == "\\" ]]; then
      out+='\\'
    else
      out+="$c"
    fi
  done
  printf '%s' "$out"
}

desktop_escape_exec() {
  local s="$1" out='' i c
  for ((i = 0; i < ${#s}; i++)); do
    c="${s:i:1}"
    case "$c" in
      '\') out+='\\\\' ;;
      '"') out+='\\"' ;;
      '`') out+='\\`' ;;
      '$') out+='\\$' ;;
      '%') out+='%%' ;;
      *) out+="$c" ;;
    esac
  done
  printf '%s' "$out"
}

install_desktop() {
  local apps_dir="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
  local desktop="$apps_dir/d2-magica.desktop"
  local icon="$GAME_DIR/icon.png"
  [[ -f "$icon" ]] || icon="applications-games"
  mkdir -p "$apps_dir"
  local tmp
  tmp="$(mktemp "${desktop}.tmp.XXXXXX")"
  local exec_value path_value icon_value
  exec_value="$(desktop_escape_exec "$GAME_DIR/play.sh")"
  path_value="$(desktop_escape_path "$GAME_DIR")"
  icon_value="$(desktop_escape_path "$icon")"
  cat > "$tmp" <<EOF
[Desktop Entry]
Type=Application
Name=Diablo II: Magicka
Comment=Diablo II: Lord of Destruction with Magicka Mod
Exec="$exec_value"
Path=$path_value
Icon=$icon_value
Terminal=false
Categories=Game;RolePlaying;
StartupNotify=true
EOF
  mv -f "$tmp" "$desktop"
  chmod 0644 "$desktop"
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$apps_dir" >/dev/null 2>&1 || true
  fi
}

DESKTOP_MODE=auto
FORWARD=()
while (($# > 0)); do
  case "$1" in
    -h|--help)
      usage
      exit 0
      ;;
    --install-desktop)
      DESKTOP_MODE=force
      shift
      ;;
    --no-desktop)
      DESKTOP_MODE=never
      shift
      ;;
    --)
      shift
      FORWARD+=("$@")
      break
      ;;
    *)
      FORWARD+=("$1")
      shift
      ;;
  esac
done

if [[ "$DESKTOP_MODE" == "force" ]]; then
  install_desktop
  exit 0
fi

if [[ "$DESKTOP_MODE" == "auto" ]]; then
  desktop="${XDG_DATA_HOME:-$HOME/.local/share}/applications/d2-magica.desktop"
  expected_exec="Exec=\"$(desktop_escape_exec "$GAME_DIR/play.sh")\""
  if [[ ! -f "$desktop" ]] || ! grep -Fqx -- "$expected_exec" "$desktop"; then
    install_desktop
  fi
fi

export WINEPREFIX="${WINEPREFIX:-$GAME_DIR/wineprefix}"
export WINEDLLOVERRIDES="${WINEDLLOVERRIDES:+$WINEDLLOVERRIDES;}ddraw=n,b"

if [[ -f "$WINEPREFIX/user.reg" ]]; then
  patch_user_reg "$WINEPREFIX/user.reg" "$GAME_DIR"
fi

INI="$GAME_DIR/PlugY.ini"
ARGS=()
if [[ ! -f "$INI" ]] || ! LC_ALL=C awk '
  { line = $0; sub(/\r$/, "", line); ll = tolower(line)
    if (ll ~ /^[[:space:]]*\[/) {
      in_l = (ll ~ /^[[:space:]]*\[launching\][[:space:]]*$/)
      next
    }
    if (in_l && ll ~ /^[[:space:]]*param[[:space:]]*=/) {
      val = line; sub(/^[^=]*=/, "", val)
      n = split(val, a, /[[:space:]]+/)
      for (i = 1; i <= n; i++) {
        t = tolower(a[i])
        if (t == "-direct") d = 1
        if (t == "-txt") x = 1
      }
    }
  }
  END { exit(d && x ? 0 : 1) }
' < "$INI"; then
  ARGS=(-3dfx -direct -txt)
fi
if ((${#FORWARD[@]} > 0)); then
  ARGS+=("${FORWARD[@]}")
fi

cd "$GAME_DIR"
exec wine PlugY.exe "${ARGS[@]}"
