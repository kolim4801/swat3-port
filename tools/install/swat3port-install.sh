#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# SWAT 3 native-port installer (LEGAL.md §2, MASTER-PLAN §3/§8 L1).
#
# Ships ZERO original game files. Verifies the user's own legally purchased GOG
# installer (setup_swat3_tgoty_2.0.0.32.exe via innoextract) or unpacked game
# folder against SHA-256 manifests in manifests/, copies verified game data into
# a clean user data prefix, and writes settings.ini without ever modifying the
# original source installation.
#
# Exit codes:
#   0 = success
#   1 = SHA-256 verification failed or missing game file
#   2 = usage / argument error
#   3 = missing external dependency (innoextract / sha256sum)
set -eu

SELF_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
if [ -d "$SELF_DIR/../../manifests" ]; then
  REPO_ROOT=$(CDPATH='' cd -- "$SELF_DIR/../.." && pwd -P)
elif [ -d "$SELF_DIR/manifests" ]; then
  REPO_ROOT=$SELF_DIR
else
  REPO_ROOT=$(pwd -P)
fi

SOURCE=${SWAT3_SOURCE:-}
DEST=${SWAT3_DATA_DIR:-${XDG_DATA_HOME:-$HOME/.local/share}/swat3port}
BINDIR=${SWAT3_BIN_DIR:-$HOME/.local/bin}
MANIFEST=${SWAT3_MANIFEST:-}
INSTALLER_MANIFEST="$REPO_ROOT/manifests/gog-2.0.0.32-en-installer.sha256"
INSTALLED_MANIFEST="$REPO_ROOT/manifests/gog-2.0.0.32-en-installed.sha256"
ASSUME_YES=0
PREBUILT=0
UNINSTALL=0
GAME_DIR=""
COVER_OVERWRITE=0
COVER_URL=${SWAT3_COVER_URL:-https://goodoldgames.dev/media/vim1s-cover-swat3.png}
WIN_W=800
WIN_H=600
FULLSCREEN=0
AIM_ASSIST=auto

TMP_STAGE=""
TMP_MAN=""
TMP_COVER=""
cleanup() {
  if [ -n "$TMP_STAGE" ] && [ -d "$TMP_STAGE" ]; then
    rm -rf "$TMP_STAGE"
  fi
  if [ -n "$TMP_MAN" ] && [ -f "$TMP_MAN" ]; then
    rm -f "$TMP_MAN"
  fi
  if [ -n "$TMP_COVER" ] && [ -f "$TMP_COVER" ]; then
    rm -f "$TMP_COVER"
  fi
}
trap cleanup EXIT INT TERM

usage() {
  cat >&2 <<USAGE
Usage: swat3port-install.sh --source <setup_swat3_*.exe | gamedata-dir> [options]
       swat3port-install.sh --uninstall [--dest DIR]

Options:
  --source PATH         GOG offline installer (.exe) or unpacked SWAT 3 folder
  --dest DIR            Target data prefix (default: \$XDG_DATA_HOME/swat3port)
  --bindir DIR          Target binary dir when --prebuilt is set (default: ~/.local/bin)
  --prebuilt            Install bundled bin/swat3port into --bindir
  --game-dir DIR        Console game folder receiving cover.png
  --cover-overwrite     Replace an existing different cover.png in --game-dir
  --uninstall           Remove marker-guarded installed game data (preserves settings.ini)
  --manifest FILE       Explicit SHA-256 manifest override
  --resolution WxH      Window resolution (default: 800x600)
  --fullscreen          Enable fullscreen in generated settings.ini
  --aim-assist MODE     off | on | auto (default: auto; mapping layer only)
  --yes, -y             Non-interactive mode
  --help, -h            Show this help
USAGE
}

while [ $# -gt 0 ]; do
  case "$1" in
    --source)
      [ $# -ge 2 ] || { usage; exit 2; }
      SOURCE=$2; shift 2 ;;
    --dest)
      [ $# -ge 2 ] || { usage; exit 2; }
      DEST=$2; shift 2 ;;
    --bindir)
      [ $# -ge 2 ] || { usage; exit 2; }
      BINDIR=$2; shift 2 ;;
    --prebuilt)
      PREBUILT=1; shift ;;
    --game-dir)
      [ $# -ge 2 ] || { usage; exit 2; }
      GAME_DIR=$2; shift 2 ;;
    --cover-overwrite)
      COVER_OVERWRITE=1; shift ;;
    --uninstall)
      UNINSTALL=1; shift ;;
    --manifest)
      [ $# -ge 2 ] || { usage; exit 2; }
      MANIFEST=$2; shift 2 ;;
    --resolution)
      [ $# -ge 2 ] || { usage; exit 2; }
      WIN_W=${2%x*}
      WIN_H=${2#*x}
      shift 2 ;;
    --fullscreen)
      FULLSCREEN=1; shift ;;
    --aim-assist)
      [ $# -ge 2 ] || { usage; exit 2; }
      AIM_ASSIST=$2; shift 2 ;;
    --yes|-y|--non-interactive)
      ASSUME_YES=1; shift ;;
    --help|-h)
      usage; exit 0 ;;
    *)
      echo "swat3port-install: unknown option '$1'" >&2
      usage
      exit 2 ;;
  esac
done

if [ "$UNINSTALL" -eq 1 ]; then
  if [ ! -f "$DEST/.swat3port-marker" ]; then
    echo "swat3port-install: refusing --uninstall ($DEST/.swat3port-marker not found)" >&2
    exit 1
  fi
  rm -rf "$DEST/gamedata" "$DEST/.swat3port-marker"
  echo "swat3port-install: removed $DEST/gamedata (settings.ini preserved)"
  exit 0
fi

if [ -z "$SOURCE" ]; then
  echo "swat3port-install: --source is required" >&2
  usage
  exit 2
fi

if [ "$PREBUILT" -eq 1 ] && [ ! -x "$REPO_ROOT/bin/swat3port" ]; then
  echo "swat3port-install: --prebuilt requested, but $REPO_ROOT/bin/swat3port not found" >&2
  exit 1
fi

sha256_file() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  else
    echo "swat3port-install: neither sha256sum nor shasum found" >&2
    exit 3
  fi
}

GAME_SRC=""
if [ -f "$SOURCE" ]; then
  if [ -z "$MANIFEST" ] && [ -f "$INSTALLER_MANIFEST" ]; then
    WANT_EXE=$(awk '!/^#/ && NF >= 2 {print $1; exit}' "$INSTALLER_MANIFEST")
    GOT_EXE=$(sha256_file "$SOURCE")
    if [ "$GOT_EXE" != "$WANT_EXE" ]; then
      echo "swat3port-install: installer SHA-256 mismatch ($GOT_EXE != $WANT_EXE)" >&2
      exit 1
    fi
    echo "swat3port-install: verified installer SHA-256 ($GOT_EXE)"
  fi
  if ! command -v innoextract >/dev/null 2>&1; then
    echo "swat3port-install: innoextract is required to unpack .exe installers" >&2
    exit 3
  fi
  TMP_STAGE=$(mktemp -d "${TMPDIR:-/tmp}/swat3-stage.XXXXXX")
  innoextract --silent --extract --output-dir "$TMP_STAGE" "$SOURCE"
  if [ -d "$TMP_STAGE/app" ]; then
    GAME_SRC="$TMP_STAGE/app"
  else
    GAME_SRC="$TMP_STAGE"
  fi
elif [ -d "$SOURCE" ]; then
  if [ -d "$SOURCE/app" ] && [ -f "$SOURCE/app/Swatdata.res" ]; then
    GAME_SRC="$SOURCE/app"
  else
    GAME_SRC="$SOURCE"
  fi
else
  echo "swat3port-install: source '$SOURCE' does not exist" >&2
  exit 1
fi

VERIFY_MAN="$MANIFEST"
if [ -z "$VERIFY_MAN" ]; then
  VERIFY_MAN="$INSTALLED_MANIFEST"
fi

if [ ! -f "$VERIFY_MAN" ]; then
  echo "swat3port-install: manifest '$VERIFY_MAN' not found" >&2
  exit 1
fi

MAN_ABS="$(CDPATH='' cd -- "$(dirname -- "$VERIFY_MAN")" && pwd -P)/$(basename -- "$VERIFY_MAN")"
COUNT=$(awk '!/^#/ && NF >= 2 {c++} END {print c+0}' "$MAN_ABS")
if [ "$COUNT" -eq 0 ]; then
  echo "swat3port-install: empty manifest '$MAN_ABS'" >&2
  exit 1
fi

echo "swat3port-install: verifying $COUNT files in '$GAME_SRC' against '$MAN_ABS'..."
TMP_MAN=$(mktemp "${TMPDIR:-/tmp}/swat3-man.XXXXXX")
TMP_MAN="$(CDPATH='' cd -- "$(dirname -- "$TMP_MAN")" && pwd -P)/$(basename -- "$TMP_MAN")"
grep -v '^[[:space:]]*#' "$MAN_ABS" | grep -v '^[[:space:]]*$' > "$TMP_MAN"
if ! awk '!/^[0-9a-fA-F]{64} [ *].+$/ { bad=1 } END { exit (NR == 0 || bad) }' "$TMP_MAN"; then
  echo "swat3port-install: malformed SHA-256 manifest line in '$MAN_ABS'" >&2
  exit 1
fi
VERIFY_OK=0
if command -v sha256sum >/dev/null 2>&1; then
  if ( cd "$GAME_SRC" && sha256sum -c "$TMP_MAN" >/dev/null 2>&1 ); then
    VERIFY_OK=1
  fi
elif command -v shasum >/dev/null 2>&1; then
  if ( cd "$GAME_SRC" && shasum -a 256 -c "$TMP_MAN" >/dev/null 2>&1 ); then
    VERIFY_OK=1
  fi
else
  rm -f "$TMP_MAN"
  echo "swat3port-install: neither sha256sum nor shasum found" >&2
  exit 3
fi
rm -f "$TMP_MAN"

if [ "$VERIFY_OK" -ne 1 ]; then
  echo "swat3port-install: SHA-256 verification failed for '$GAME_SRC'" >&2
  exit 1
fi

if [ "$ASSUME_YES" -eq 0 ] && [ -t 0 ]; then
  printf "Aim assist for controller [auto/on/off] (%s): " "$AIM_ASSIST"
  read -r ans || true
  if [ -n "${ans:-}" ]; then AIM_ASSIST=$ans; fi
fi

mkdir -p "$DEST/gamedata"
cp -R "$GAME_SRC/." "$DEST/gamedata/"
printf 'swat3port-1.0.0\n' > "$DEST/.swat3port-marker"

cat > "$DEST/settings.ini" <<INI
# Generated by swat3port-install ($COUNT verified files)
[video]
width = $WIN_W
height = $WIN_H
fullscreen = $FULLSCREEN

[input]
aim_assist = $AIM_ASSIST
sensitivity_x = 1.00
sensitivity_y = 1.00
deadzone_left = 0.15
deadzone_right = 0.12
INI

if [ "$PREBUILT" -eq 1 ]; then
  mkdir -p "$BINDIR"
  install -m 755 "$REPO_ROOT/bin/swat3port" "$BINDIR/swat3port"
  if [ -x "$REPO_ROOT/bin/swat3port-static" ]; then
    install -m 755 "$REPO_ROOT/bin/swat3port-static" "$BINDIR/swat3port-static"
  fi
  if [ -x "$REPO_ROOT/bin/swat3port-vim1s" ]; then
    install -m 755 "$REPO_ROOT/bin/swat3port-vim1s" "$BINDIR/swat3port-vim1s"
  fi
  echo "swat3port-install: installed prebuilt binary to '$BINDIR/swat3port'"
fi

install_cover() {
  TMP_COVER=$(mktemp "${TMPDIR:-/tmp}/swat3-cover.XXXXXX" 2>/dev/null || true)
  [ -n "$TMP_COVER" ] || return 0
  _ok=0
  if command -v curl >/dev/null 2>&1 && curl -fsSL --max-time 10 -o "$TMP_COVER" -- "$COVER_URL" 2>/dev/null; then
    _ok=1
  elif command -v wget >/dev/null 2>&1 && wget -q -T 10 -O "$TMP_COVER" -- "$COVER_URL" 2>/dev/null; then
    _ok=1
  fi
  if [ "$_ok" -eq 1 ]; then
    _sig=$(od -An -tx1 -N 8 "$TMP_COVER" 2>/dev/null | tr -d ' \t\n\r' || true)
    if [ "$_sig" != "89504e470d0a1a0a" ]; then
      _ok=0
    fi
  fi
  if [ "$_ok" -ne 1 ]; then
    rm -f "$TMP_COVER"
    TMP_COVER=""
    echo "swat3port-install: warning: could not download console cover (continuing offline)" >&2
    return 0
  fi
  chmod 0644 "$TMP_COVER" 2>/dev/null || true
  cp -f "$TMP_COVER" "$DEST/cover.png.new" && mv -f "$DEST/cover.png.new" "$DEST/cover.png"
  _gdir=$GAME_DIR
  if [ -z "$_gdir" ] && [ -f "$DEST/launch.sh" ]; then
    _gdir=$DEST
  fi
  if [ -n "$_gdir" ]; then
    if [ ! -f "$_gdir/launch.sh" ]; then
      echo "swat3port-install: warning: no launch.sh in '$_gdir'; not placing cover.png there" >&2
    elif [ -f "$_gdir/cover.png" ] && ! cmp -s "$TMP_COVER" "$_gdir/cover.png" && [ "$COVER_OVERWRITE" -ne 1 ]; then
      echo "swat3port-install: kept existing '$_gdir/cover.png' (use --cover-overwrite to replace it)"
    else
      cp -f "$TMP_COVER" "$_gdir/cover.png.new" && mv -f "$_gdir/cover.png.new" "$_gdir/cover.png"
      echo "swat3port-install: installed console cover '$_gdir/cover.png'"
    fi
  fi
  rm -f "$TMP_COVER"
  TMP_COVER=""
}

install_cover

echo "swat3port-install: installed $COUNT verified files to '$DEST/gamedata'"
exit 0
