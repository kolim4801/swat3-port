#!/bin/sh
set -eu
export TMPDIR=/srv/storage/tmp
ver= out=
while [ "$#" -gt 0 ]; do
    case $1 in
        --version|--out) [ "$#" -ge 2 ] || { echo "Missing value for $1" >&2; exit 1; }; case $1 in --version) ver=$2 ;; --out) out=$2 ;; esac; shift 2 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done
case $ver in ''|*[!0-9A-Za-z._-]*) echo 'Invalid version' >&2; exit 1 ;; esac
[ -n "$out" ] || { echo 'Missing --out' >&2; exit 1; }
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
mkdir -p "$out"
out=$(CDPATH= cd -- "$out" && pwd -P)
sdl=/srv/storage/tmp/ja2-win64-deps/sdl2-unpack/SDL2-2.30.11/x86_64-w64-mingw32
work=$(mktemp -d "$TMPDIR/swat3-windows.XXXXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM
stage=$work/stage
mkdir -p "$stage/bin" "$stage/manifests"
cat > "$work/toolchain.cmake" <<'TOOLCHAIN'
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc-posix)
set(CMAKE_FIND_ROOT_PATH /usr/x86_64-w64-mingw32 /srv/storage/tmp/ja2-win64-deps/sdl2-unpack/SDL2-2.30.11/x86_64-w64-mingw32)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
TOOLCHAIN
mkdir -p "$work/pkgconfig"
cat > "$work/pkgconfig/sdl2.pc" <<EOF
prefix=$sdl
libdir=\${prefix}/lib
includedir=\${prefix}/include
Name: sdl2
Description: SDL2 MinGW
Version: 2.30.11
Libs: -L\${libdir} -lSDL2
Cflags: -I\${includedir}/SDL2 -I\${includedir} -DSDL_MAIN_HANDLED
EOF
PKG_CONFIG_PATH= PKG_CONFIG_LIBDIR="$work/pkgconfig" cmake -S "$root" -B "$work/build" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$work/toolchain.cmake" -DSWAT3_WITH_VORBISFILE=OFF -DSWAT3_BUILD_INSTALLER=ON \
    -DCMAKE_BUILD_TYPE=Release '-DCMAKE_EXE_LINKER_FLAGS=-static-libgcc -Wl,--stack,16777216'
cmake --build "$work/build" --target swat3port swat3-setup-gui
cp "$work/build/swat3port.exe" "$work/build/swat3-setup-gui.exe" "$sdl/bin/SDL2.dll" "$stage/bin/"
for binary in "$stage"/bin/*.exe "$stage"/bin/*.dll; do
    x86_64-w64-mingw32-objdump -p "$binary" > "$work/engine-imports"
    if grep -iq 'DLL Name: libwinpthread-1.dll' "$work/engine-imports"; then
        cp /usr/x86_64-w64-mingw32/lib/libwinpthread-1.dll "$stage/bin/"
    fi
done
system_dll() {
    case $1 in
        kernel32.dll|kernelbase.dll|user32.dll|gdi32.dll|gdi32full.dll|advapi32.dll|shell32.dll|ole32.dll|oleaut32.dll|comdlg32.dll|comctl32.dll|winmm.dll|winspool.drv|imm32.dll|version.dll|setupapi.dll|cfgmgr32.dll|ws2_32.dll|iphlpapi.dll|psapi.dll|ntdll.dll|msvcrt.dll|ucrtbase.dll|shlwapi.dll|bcrypt.dll|crypt32.dll|secur32.dll|rpcrt4.dll|dwmapi.dll|hid.dll|wininet.dll|winhttp.dll|avrt.dll|normaliz.dll|api-ms-win-*.dll|ext-ms-win-*.dll) return 0 ;;
        *) return 1 ;;
    esac
}
imports() {
    x86_64-w64-mingw32-objdump -p "$1" > "$work/imports" || return 1
    awk '/DLL Name:/ {print $3}' "$work/imports" > "$work/dlls"
    [ -s "$work/dlls" ] || return 1
    while IFS= read -r dll; do
        lower=$(printf '%s' "$dll" | tr '[:upper:]' '[:lower:]')
        if system_dll "$lower"; then continue; fi
        if [ "$2" = bundled ]; then
            case $lower in sdl2.dll) [ -f "$stage/bin/SDL2.dll" ] && continue ;; libwinpthread-1.dll) [ -f "$stage/bin/libwinpthread-1.dll" ] && continue ;; esac
        fi
        echo "Unapproved import in $1: $dll" >&2; return 1
    done < "$work/dlls"
}
inno=/srv/storage/projects/realmrun/stage/innoextract/win64/innoextract.exe
[ -f "$inno" ] && imports "$inno" system || { echo 'Missing or unsafe innoextract.exe' >&2; exit 1; }
cp "$inno" "$stage/bin/"
for binary in "$stage"/bin/*.exe "$stage"/bin/*.dll; do imports "$binary" bundled || exit 1; done
cp "$root"/packaging/windows/Play.bat "$root"/packaging/windows/Setup.bat "$root"/packaging/windows/SETUP-WINDOWS.txt "$stage/"
cp "$root"/manifests/*.sha256 "$stage/manifests/"
for file in README.md LICENSE LICENSE-docs LEGAL.md; do cp "$root/$file" "$stage/"; done
base=swat3port-$ver-win64
(cd "$stage" && zip -qr "$out/$base.zip" .)
makensis -WX "-DVERSION=$ver" "-DSTAGE=$stage" "-DOUTPUT=$out/$base-setup.exe" "$root/packaging/windows/swat3-installer.nsi"
(cd "$out" && sha256sum "$base.zip" "$base-setup.exe" > "$base.sha256")
