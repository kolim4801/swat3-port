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
MANIFEST=${SWAT3_MANIFEST:-}
INSTALLER_MANIFEST="$REPO_ROOT/manifests/gog-2.0.0.32-en-installer.sha256"
INSTALLED_MANIFEST="$REPO_ROOT/manifests/gog-2.0.0.32-en-installed.sha256"
ASSUME_YES=0
WIN_W=800
WIN_H=600
FULLSCREEN=0
AIM_ASSIST=auto

TMP_STAGE=""
cleanup() {
  if [ -n "$TMP_STAGE" ] && [ -d "$TMP_STAGE" ]; then
    rm -rf "$TMP_STAGE"
  fi
}
trap cleanup EXIT INT TERM

usage() {
  cat >&2 <<USAGE
Usage: swat3port-install.sh --source <setup_swat3_*.exe | gamedata-dir> [options]

Options:
  --source PATH         GOG offline installer (.exe) or unpacked SWAT 3 folder
  --dest DIR            Target data prefix (default: \$XDG_DATA_HOME/swat3port)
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

if [ -z "$SOURCE" ]; then
  echo "swat3port-install: --source is required" >&2
  usage
  exit 2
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

echo "swat3port-install: verifying files in '$GAME_SRC' against '$VERIFY_MAN'..."
FAIL=0
COUNT=0
while IFS= read -r line || [ -n "$line" ]; do
  case "$line" in
    ""|\#*) continue ;;
  esac
  want=$(printf '%s\n' "$line" | awk '{print $1}')
  rel=$(printf '%s\n' "$line" | sed 's/^[0-9a-fA-F]* [ *]*//')
  target="$GAME_SRC/$rel"
  if [ ! -f "$target" ]; then
    echo "swat3port-install: missing required file '$rel'" >&2
    FAIL=1
    break
  fi
  got=$(sha256_file "$target")
  if [ "$got" != "$want" ]; then
    echo "swat3port-install: SHA-256 mismatch on '$rel' ($got != $want)" >&2
    FAIL=1
    break
  fi
  COUNT=$((COUNT + 1))
done < "$VERIFY_MAN"

if [ "$FAIL" -ne 0 ] || [ "$COUNT" -eq 0 ]; then
  exit 1
fi

if [ "$ASSUME_YES" -eq 0 ] && [ -t 0 ]; then
  printf "Aim assist for controller [auto/on/off] (%s): " "$AIM_ASSIST"
  read -r ans || true
  if [ -n "${ans:-}" ]; then AIM_ASSIST=$ans; fi
fi

mkdir -p "$DEST/gamedata"
cp -R "$GAME_SRC/." "$DEST/gamedata/"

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

echo "swat3port-install: installed $COUNT verified files to '$DEST/gamedata'"
exit 0
