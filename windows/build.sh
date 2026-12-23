#!/usr/bin/env bash
# Builds Botched Sync for Windows and wraps it in an installer
# (dist/BotchedSync-Setup-<version>.exe). Run it in an MSYS2 "UCRT64" shell
# (https://www.msys2.org), with libzune cloned next to this folder:
#
#     cd ~ && git clone https://github.com/8565a/Botched-Sync.git zunesync
#     git clone https://github.com/badgeromen/libzune.git libzune
#     bash zunesync/windows/build.sh --deps     # --deps installs the build tools first
#
# The GitHub Actions workflow (.github/workflows/windows.yml) runs this too.
# Optional: ZADIG=/path/to/zadig.exe bundles Zadig (the Zune driver helper, by hand),
# ZUNE_DRIVER=/path/to/wdi-simple.exe (from libwdi) the one-click driver install.
# License: GPL-3.0-or-later
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIBZUNE="${LIBZUNE_DIR:-$(dirname "$HERE")/libzune}"
BUILD="$HERE/build-windows"
STAGE="$HERE/dist/BotchedSync"
say() { printf '\n==> %s\n' "$*"; }

[ "${MSYSTEM:-}" = UCRT64 ] || { echo "Run this in an MSYS2 UCRT64 shell (MSYSTEM=UCRT64)." >&2; exit 1; }

if [ "${1:-}" = --deps ]; then
    say "installing build tools (pacman)"
    pacman -S --needed --noconfirm git \
        mingw-w64-ucrt-x86_64-{toolchain,cmake,ninja,pkgconf,qt6-base,qt6-declarative,qt6-websockets,qt6-tools,qt6-imageformats,taglib,mpv,ffmpeg,libusb,libgcrypt,openssl,libsystre}
fi
[ -f "$LIBZUNE/src/device.c" ] || { echo "libzune not found at $LIBZUNE (git clone https://github.com/badgeromen/libzune.git there)." >&2; exit 1; }

VERSION="$(sed -n 's/^project(zunesync VERSION \([0-9.]*\).*/\1/p' "$HERE/CMakeLists.txt")"

say "1/4 building Botched Sync $VERSION"
cmake -S "$HERE" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DLIBZUNE_DIR="$LIBZUNE"
cmake --build "$BUILD"

say "2/4 gathering the program and the Qt parts it uses"
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$BUILD/BotchedSync.exe" "$BUILD/zunecheck.exe" "$STAGE/"
strip "$STAGE"/*.exe || true
DEPLOY="$(command -v windeployqt6 || command -v windeployqt-qt6 || command -v windeployqt)"
"$DEPLOY" --release --qmldir "$HERE/qml" --no-translations --no-system-d3d-compiler --no-opengl-sw \
    --dir "$STAGE" "$STAGE/BotchedSync.exe"
# ffmpeg/ffprobe: libzune runs them for video and pictures.
cp /ucrt64/bin/ffmpeg.exe /ucrt64/bin/ffprobe.exe "$STAGE/"

say "3/4 copying every library they need"
# Keep adding the MSYS2 DLLs that anything in the folder links to, until nothing new turns up.
while :; do
    added=0
    while read -r dll; do
        name="$(basename "$dll")"
        [ -e "$STAGE/$name" ] && continue
        cp "$dll" "$STAGE/"
        added=$((added + 1))
    done < <(find "$STAGE" -iname '*.exe' -o -iname '*.dll' | while read -r f; do ldd "$f" 2>/dev/null; done \
             | awk '{print $3}' | grep -i '^/ucrt64/bin/' | sort -u)
    [ "$added" -eq 0 ] && break
done
# Licenses, and Zadig if we have it.
cp "$LIBZUNE/LICENSE" "$STAGE/COPYING.txt"
[ -n "${ZADIG:-}" ] && [ -f "$ZADIG" ] && cp "$ZADIG" "$STAGE/zadig.exe" && echo "bundled Zadig"
# ZUNE_DRIVER=/path/to/wdi-simple.exe (libwdi): the one-click Zune driver install
[ -n "${ZUNE_DRIVER:-}" ] && [ -f "$ZUNE_DRIVER" ] && cp "$ZUNE_DRIVER" "$STAGE/zune-driver.exe" && echo "bundled the Zune driver helper"
cp "$HERE/windows/botched-sync.ico" "$STAGE/"

say "4/4 making the installer"
MAKENSIS="$(command -v makensis || true)"
[ -n "$MAKENSIS" ] || for p in "/c/Program Files (x86)/NSIS/makensis.exe" "/c/Program Files/NSIS/makensis.exe"; do
    [ -x "$p" ] && MAKENSIS="$p" && break
done
if [ -z "$MAKENSIS" ]; then
    echo "NSIS isn't installed, so no installer was made (install it with: winget install NSIS.NSIS)."
    echo "The program itself is ready in $STAGE (run BotchedSync.exe)."
    exit 0
fi
"$MAKENSIS" -V2 -DVERSION="$VERSION" -DSTAGE="$(cygpath -w "$STAGE")" \
    -DOUTFILE="$(cygpath -w "$HERE/dist/BotchedSync-Setup-$VERSION.exe")" "$(cygpath -w "$HERE/windows/installer.nsi")"
echo
echo "Made $HERE/dist/BotchedSync-Setup-$VERSION.exe"
