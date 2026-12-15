#!/bin/bash
# Botched Sync for Mac: builds "Botched Sync.app" and packs it as
#   dist/Botched_Sync-<version>-macOS-<arm64|x86_64>.zip   (what the app updates itself from)
#   dist/Botched_Sync-<version>-macOS-<arm64|x86_64>.dmg   (what people download: drag it into Applications)
# Needs Homebrew:  brew install qt mpv taglib libusb libgcrypt ffmpeg openssl@3 pkg-config
# and libzune cloned next to this folder (git clone https://github.com/badgeromen/libzune.git ../libzune).
# GitHub builds it with .github/workflows/mac.yml (Apple Silicon machines can queue for a while).
#
# The app isn't signed with an Apple developer ID (that costs $99 a year), only "ad-hoc",
# so the first time it opens macOS says it's from an unidentified developer:
# right-click it > Open, or System Settings > Privacy & Security > Open Anyway.
# License: GPL-3.0-or-later
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
cd "$HERE"
say() { printf '\n== %s\n' "$*"; }

BREW="$(brew --prefix)"
ARCH="$(uname -m)"   # arm64 (Apple Silicon) or x86_64 (Intel)
VERSION="$(sed -n 's/^set(BOTCHED_PACKAGE_VERSION "\(.*\)")/\1/p' CMakeLists.txt)"
VERSION="${VERSION/\~/-}"
[ -n "$VERSION" ] || VERSION="$(sed -n 's/^project(zunesync VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)"
BUILD="$HERE/build-mac"
DIST="$HERE/dist"
NAME="Botched_Sync-$VERSION-macOS-$ARCH"
rm -rf "$BUILD" "$DIST"
mkdir -p "$BUILD" "$DIST"

say "1/5 app icon"
ICONSET="$BUILD/botched.iconset"
mkdir -p "$ICONSET"
for s in 16 32 128 256 512; do
    sips -z $s $s assets/botched-icon.png --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
    d=$((s * 2)); [ $d -gt 1024 ] && d=1024
    sips -z $d $d assets/botched-icon.png --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o assets/botched-sync.icns

say "2/5 building Botched Sync $VERSION for $ARCH"
export PKG_CONFIG_PATH="$BREW/opt/libgcrypt/lib/pkgconfig:$BREW/opt/libgpg-error/lib/pkgconfig:$BREW/opt/openssl@3/lib/pkgconfig:$BREW/opt/libusb/lib/pkgconfig:$BREW/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
# mpv's pkg-config file lists libarchive (and other "keg-only" Homebrew
# packages) that Homebrew keeps out of $BREW/lib/pkgconfig. If pkg-config
# can't find one, it drops mpv altogether and the link fails ("_mpv_create"
# not found), so add every installed package's own pkgconfig folder last.
for pc in "$BREW"/opt/*/lib/pkgconfig; do
    [ -d "$pc" ] && PKG_CONFIG_PATH="$PKG_CONFIG_PATH:$pc"
done
export PKG_CONFIG_PATH
pkg-config --exists --print-errors mpv || { echo "pkg-config can't use mpv (see above)"; exit 1; }
cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
      -DLIBZUNE_DIR="$(cd "$HERE/../libzune" && pwd)"
echo "mpv: $(pkg-config --libs mpv)"; ls -la "$(pkg-config --variable=libdir mpv)"/libmpv* || true
grep -o '[^ ]*mpv[^ ]*' "$BUILD/CMakeFiles/zunesync.dir/link.txt" || echo "(mpv isn't on the link line)"
cmake --build "$BUILD" --parallel "$(sysctl -n hw.ncpu)"

APP="$BUILD/BotchedSync.app"
[ -d "$APP" ] || { echo "the build didn't make BotchedSync.app"; exit 1; }

say "3/5 putting Qt, mpv, ffmpeg and the rest inside the app"
# ffmpeg and ffprobe next to the app (it converts songs for the Zune with them)
cp -L "$BREW/bin/ffmpeg" "$BREW/bin/ffprobe" "$APP/Contents/MacOS/"
chmod u+w "$APP/Contents/MacOS/ffmpeg" "$APP/Contents/MacOS/ffprobe"
"$(brew --prefix qt)/bin/macdeployqt" "$APP" \
    -qmldir="$HERE/qml" \
    -executable="$APP/Contents/MacOS/ffmpeg" \
    -executable="$APP/Contents/MacOS/ffprobe" \
    -always-overwrite
# Anything still pointing into Homebrew wouldn't be there on someone else's Mac.
LEFT="$(find "$APP/Contents" -type f \( -perm -u+x -o -name '*.dylib' \) -print0 \
        | xargs -0 otool -L 2>/dev/null | grep -E "^\s+$BREW/" | sort -u || true)"
if [ -n "$LEFT" ]; then
    echo "still linked to Homebrew (these would be missing on other Macs):"
    echo "$LEFT"
    exit 1
fi

say "4/5 signing (ad-hoc) and a quick start-up check"
# Apple Silicon only runs signed code; "-" is a signature without a developer ID.
codesign --force --deep --sign - "$APP"
# Start it hidden for a few seconds: a missing library shows up right away.
LOG="$BUILD/startup.log"
QT_QPA_PLATFORM=offscreen perl -e 'alarm 15; exec @ARGV' "$APP/Contents/MacOS/BotchedSync" --background >"$LOG" 2>&1 || true
if grep -E "Library not loaded|dyld|image not found|module .* is not installed|Cannot load library" "$LOG"; then
    echo "the app didn't start:"
    cat "$LOG"
    exit 1
fi

say "5/5 packing"
mv "$APP" "$DIST/Botched Sync.app"
ditto -c -k --keepParent "$DIST/Botched Sync.app" "$DIST/$NAME.zip"
STAGE="$BUILD/dmg"
mkdir -p "$STAGE"
cp -R "$DIST/Botched Sync.app" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
hdiutil create -volname "Botched Sync" -srcfolder "$STAGE" -ov -format UDZO "$DIST/$NAME.dmg" >/dev/null
rm -rf "$DIST/Botched Sync.app"
ls -lh "$DIST"
