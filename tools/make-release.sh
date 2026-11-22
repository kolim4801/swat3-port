#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Clean-room release packager for swat3port (goodoldgames.dev).
# Produces under --out DIR (default dist/, gitignored):
#   swat3-port-<ver>-<arch>.tar.gz   (arch = x86_64 | arm64)
#   SHA256SUMS-<arch>
#
# ZERO copyrighted game data is ever packed (LEGAL.md §2, check-clean.sh).
#
# Usage:
#   sh tools/make-release.sh --version 0.1.0 --arch x86_64 [--engine BIN] [--out dist]
#   sh tools/make-release.sh --version 0.1.0 --arch arm64  --engine BIN [--static-engine BIN] [--out dist]
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd -P)
VER=""
ARCH=""
ENGINE=""
STATIC_ENGINE=""
OUT="dist"

while [ $# -gt 0 ]; do
  case "$1" in
    --version)       VER=$2; shift 2 ;;
    --arch)          ARCH=$2; shift 2 ;;
    --engine)        ENGINE=$2; shift 2 ;;
    --static-engine) STATIC_ENGINE=$2; shift 2 ;;
    --out)           OUT=$2; shift 2 ;;
    -h|--help)       sed -n '3,14p' "$0"; exit 0 ;;
    *) echo "make-release: unknown option '$1'" >&2; exit 2 ;;
  esac
done

[ -n "$VER" ] || { echo "make-release: --version is required" >&2; exit 2; }
case "$ARCH" in
  x86_64) ELF_PAT="x86-64" ;;
  arm64|aarch64) ARCH="arm64"; ELF_PAT="aarch64" ;;
  *) echo "make-release: --arch must be x86_64 or arm64" >&2; exit 2 ;;
esac

HDR_VER=$(sed -n 's/^#define SWAT3_VERSION "\([0-9][0-9.]*\)"/\1/p' "$ROOT/src/core/core.h" | head -n 1)
[ "$HDR_VER" = "$VER" ] || {
  echo "make-release: src/core/core.h SWAT3_VERSION is '$HDR_VER', expected '$VER'" >&2
  exit 1
}

if [ -z "${SOURCE_DATE_EPOCH:-}" ]; then
  SOURCE_DATE_EPOCH=$(cd "$ROOT" && git log -1 --format=%ct 2>/dev/null || echo 1700000000)
fi
export SOURCE_DATE_EPOCH

mkdir -p "$OUT"
OUT=$(CDPATH='' cd -- "$OUT" && pwd -P)

if [ -z "$ENGINE" ]; then
  [ "$ARCH" = "x86_64" ] || { echo "make-release: --engine required for $ARCH" >&2; exit 1; }
  BDIR="$OUT/build-x86_64"
  cmake -S "$ROOT" -B "$BDIR" -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
  cmake --build "$BDIR" --target swat3port >/dev/null
  ENGINE="$BDIR/swat3port"
fi

file -b "$ENGINE" | grep -q "$ELF_PAT" || {
  echo "make-release: $ENGINE is not an $ELF_PAT ELF binary" >&2
  exit 1
}

STRIP_TOOL="strip"
if [ "$ARCH" = "arm64" ]; then
  if command -v aarch64-linux-gnu-strip >/dev/null 2>&1; then
    STRIP_TOOL="aarch64-linux-gnu-strip"
  elif command -v llvm-strip >/dev/null 2>&1; then
    STRIP_TOOL="llvm-strip"
  fi
fi

PKG="swat3-port-$VER-$ARCH"
STAGE="$OUT/stage-$ARCH"
rm -rf "$STAGE"
mkdir -p "$STAGE/$PKG/bin"
P="$STAGE/$PKG"

for f in CMakeLists.txt LICENSE LICENSE-docs README.md ROADMAP.md ARCHITECTURE.md DECISIONS.md LEGAL.md AGENTS.md; do
  if [ -f "$ROOT/$f" ]; then
    install -m 644 "$ROOT/$f" "$P/$f"
  fi
done
printf '%s linux-%s\n' "$VER" "$ARCH" > "$P/VERSION"
chmod 644 "$P/VERSION"

cp -R "$ROOT/src" "$ROOT/tests" "$ROOT/docs" "$ROOT/config" "$ROOT/manifests" "$ROOT/tools" "$ROOT/cmake" "$P/"

install -m 755 "$ENGINE" "$P/bin/swat3port"
"$STRIP_TOOL" "$P/bin/swat3port"

if [ -n "$STATIC_ENGINE" ]; then
  file -b "$STATIC_ENGINE" | grep -q "$ELF_PAT" || {
    echo "make-release: $STATIC_ENGINE is not an $ELF_PAT ELF binary" >&2
    exit 1
  }
  install -m 755 "$STATIC_ENGINE" "$P/bin/swat3port-static"
  "$STRIP_TOOL" "$P/bin/swat3port-static"
fi

if [ "$ARCH" = "arm64" ]; then
  cat > "$P/bin/swat3port-vim1s" << 'VIM_EOF'
#!/bin/sh
# Khadas VIM1S Wayland or KMSDRM + Mali-G31 Panfrost GLES2 launcher
set -eu
SELF_DIR=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
programs=${SWAT3_VIM1S_PROGRAMS:-/mnt/programs}
LD_SO="$programs/lib/aarch64-linux-gnu/ld-linux-aarch64.so.1"
LIB_PATH="$programs/usr/lib/aarch64-linux-gnu:$programs/usr/lib/aarch64-linux-gnu/pulseaudio:$programs/lib/aarch64-linux-gnu:/usr/lib"
if [ -x "$LD_SO" ]; then
  if [ "$programs" != /mnt/programs ]; then
    export LIBGL_DRIVERS_PATH="${LIBGL_DRIVERS_PATH:-$programs/usr/lib/aarch64-linux-gnu/dri}"
    export __EGL_VENDOR_LIBRARY_DIRS="${__EGL_VENDOR_LIBRARY_DIRS:-$programs/usr/share/glvnd/egl_vendor.d}"
    export XKB_CONFIG_ROOT="${XKB_CONFIG_ROOT:-$programs/usr/share/X11/xkb}"
    export ALSA_CONFIG_DIR="${ALSA_CONFIG_DIR:-$programs/usr/share/alsa}"
    export ALSA_PLUGIN_DIR="${ALSA_PLUGIN_DIR:-$programs/usr/lib/aarch64-linux-gnu/alsa-lib}"
  fi
  if [ -z "${SDL_VIDEODRIVER:-}" ]; then
    runtime=${XDG_RUNTIME_DIR:-/run}
    display=${WAYLAND_DISPLAY:-wayland-0}
    case "$display" in
      /*) socket=$display ;;
      *) socket=$runtime/$display ;;
    esac
    if [ -S "$socket" ]; then
      export XDG_RUNTIME_DIR="$runtime" WAYLAND_DISPLAY="$display"
      export SDL_VIDEODRIVER=wayland
    fi
  fi
  exec env SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}" \
           SDL_KMSDRM_DEVICE_INDEX="${SDL_KMSDRM_DEVICE_INDEX:-1}" \
           "$LD_SO" --library-path "$LIB_PATH" "$SELF_DIR/swat3port" --render gles2 --world-percent 40 --gpu-world "$@"
fi
exec "$SELF_DIR/swat3port" --world-percent 40 --gpu-world "$@"
VIM_EOF
  chmod 755 "$P/bin/swat3port-vim1s"
fi

# Generate internal SHA256SUMS for bundle verification (Step 1 in install guide)
(
  cd "$P"
  find bin manifests tools config src -type f | LC_ALL=C sort | xargs sha256sum > SHA256SUMS
)

# Audit the actual source worktree: the ignored dist stage has no Git entries.
# The staged bundle (including its intentional ELF engines) is checked below.
sh "$ROOT/tools/check-clean.sh" "$ROOT"
if find "$P" -type f | grep -Eiq '\.(res|scn|ccm|gsm|gsa|cmp|exe|dll|zip|ogg|mp3|bik|wav)$|(^|/)gamedata/'; then
  echo "make-release: AUDIT FAILED — forbidden game asset extension detected in $P" >&2
  exit 1
fi

RAW_TAR="$OUT/$PKG.tar"
TB="$OUT/$PKG.tar.gz"
rm -f "$RAW_TAR" "$TB"
(
  cd "$STAGE"
  find "$PKG" -exec touch -h -d "@$SOURCE_DATE_EPOCH" {} +
  tar --sort=name --format=gnu --owner=0 --group=0 --numeric-owner \
      --mtime="@$SOURCE_DATE_EPOCH" -cf "$RAW_TAR" "$PKG"
)
gzip -9n "$RAW_TAR"

( cd "$OUT" && sha256sum "$PKG.tar.gz" ) > "$OUT/SHA256SUMS-$ARCH"
cat "$OUT/SHA256SUMS-$ARCH"
