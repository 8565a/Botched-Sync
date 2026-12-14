#!/usr/bin/env bash
# Builds Botched Sync as an AppImage: one file anyone on Linux can download,
# mark as runnable and double-click. No install, no build tools on their side.
#   bash ~/zune/zunesync/packaging/make-appimage.sh
# writes ~/zune/zunesync/dist/Botched_Sync-<version>-x86_64.AppImage
#
# Run it on a computer that has run setup.sh (build tools, Qt, libzune).
# The AppImage carries Qt, mpv, FFmpeg, TagLib, libusb, libgcrypt, OpenSSL,
# ffmpeg/ffprobe and the Selawik/Oswald fonts. It runs on Linuxes as new as or
# newer than the one it was built on (it uses that system's C library), so build
# it on the oldest release you want to support.
#
# What the AppImage can't do by itself: install the Zune USB rule (that needs
# root). First-time setup in the app offers to, with a password prompt (pkexec).
#
# Uses linuxdeploy + its Qt plugin (downloaded into build-appimage/tools once).
# License: GPL-3.0-or-later
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIBZUNE="${LIBZUNE_DIR:-$(dirname "$HERE")/libzune}"
WORK="$HERE/build-appimage"
BUILD="$WORK/build"
APPDIR="$WORK/AppDir"
TOOLS="$WORK/tools"
DIST="$HERE/dist"
ARCH="$(uname -m)"
say() { printf '\n==> %s\n' "$*"; }

[ -f "$LIBZUNE/libzune.a" ] || { echo "libzune isn't built at $LIBZUNE. Run setup.sh first." >&2; exit 1; }
VERSION="$(sed -n 's/^set(BOTCHED_PACKAGE_VERSION "\(.*\)")/\1/p' "$HERE/CMakeLists.txt")"
VERSION="${VERSION/\~/-}"   # 1.0.0-alpha1 in the file name

say "1/4 getting linuxdeploy and its Qt plugin (first time only)"
mkdir -p "$TOOLS"
fetch() {   # fetch <file> <url>
    [ -x "$TOOLS/$1" ] && return 0
    curl --fail --location --silent --show-error -o "$TOOLS/$1" "$2"
    chmod +x "$TOOLS/$1"
}
fetch "linuxdeploy-$ARCH.AppImage" \
    "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$ARCH.AppImage"
fetch "linuxdeploy-plugin-qt-$ARCH.AppImage" \
    "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-$ARCH.AppImage"

say "2/4 building Botched Sync $VERSION (release)"
cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DLIBZUNE_DIR="$LIBZUNE" >/dev/null
cmake --build "$BUILD" -j"$(nproc)"

say "3/4 laying out the AppDir"
rm -rf "$APPDIR"
install -D -m 755 "$BUILD/zunesync" "$APPDIR/usr/bin/botched-sync"
install -D -m 755 "$BUILD/zunecheck" "$APPDIR/usr/bin/zunecheck"
extra=()
for tool in ffmpeg ffprobe; do   # libzune runs these for video and pictures
    if command -v "$tool" >/dev/null; then
        install -D -m 755 "$(command -v "$tool")" "$APPDIR/usr/bin/$tool"
        extra+=(--executable "$APPDIR/usr/bin/$tool")
    fi
done
fonts=0
for f in "$HOME"/.local/share/fonts/selawik/*.ttf "$HOME"/.local/share/fonts/oswald/*.ttf; do
    [ -f "$f" ] || continue
    install -D -m 644 "$f" "$APPDIR/usr/share/fonts/botched-sync/$(basename "$f")"
    fonts=$((fonts + 1))
done
[ "$fonts" -gt 0 ] || echo "(no Selawik/Oswald in ~/.local/share/fonts: the AppImage will use system fonts)"
install -D -m 644 "$HERE/assets/botched-icon-256.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/botched-sync.png"
install -D -m 644 "$LIBZUNE/packaging/68-zuuned.rules" "$APPDIR/usr/share/botched-sync/68-zuuned.rules"
mkdir -p "$APPDIR/usr/share/applications"
cat > "$APPDIR/usr/share/applications/botched-sync.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Botched Sync
Comment=Sync music, videos, podcasts and audiobooks to your Zune
Exec=botched-sync
Icon=botched-sync
Terminal=false
Categories=AudioVideo;Audio;Player;
StartupWMClass=zunesync
EOF

say "4/4 bundling libraries and packing the AppImage"
QMAKE_BIN="$(command -v qmake6 || ls /usr/lib/qt6/bin/qmake 2>/dev/null || command -v qmake || true)"
[ -n "$QMAKE_BIN" ] || { echo "qmake for Qt 6 not found (apt install qt6-base-dev-tools)." >&2; exit 1; }
export QMAKE="$QMAKE_BIN"
export QML_SOURCES_PATHS="$HERE/qml"                  # finds the QML modules the app imports
export EXTRA_QT_MODULES="websockets"
# Wayland as well as X11, when Qt's Wayland plugins are installed (apt install qt6-wayland)
PLUGDIR="$("$QMAKE" -query QT_INSTALL_PLUGINS 2>/dev/null || true)"
wayland_deps=()
if [ -f "$PLUGDIR/platforms/libqwayland-egl.so" ]; then
    export EXTRA_PLATFORM_PLUGINS="libqwayland-egl.so;libqwayland-generic.so"
    # the Wayland platform plugin is no use without these (OpenGL buffers, window shells,
    # title bars): without them Qt says "Available client buffer integrations: QList()"
    for d in wayland-graphics-integration-client wayland-shell-integration wayland-decoration-client; do
        if [ -d "$PLUGDIR/$d" ]; then
            mkdir -p "$APPDIR/usr/plugins/$d"
            cp -a "$PLUGDIR/$d/." "$APPDIR/usr/plugins/$d/"
            for so in "$APPDIR/usr/plugins/$d"/*.so; do
                [ -f "$so" ] && wayland_deps+=(--deploy-deps-only "$so")
            done
        fi
    done
else
    echo "(Qt's Wayland plugins aren't installed: the AppImage will use X11/XWayland. apt install qt6-wayland to include them.)"
fi
export APPIMAGE_EXTRACT_AND_RUN=1                     # works without FUSE
export LDAI_OUTPUT="$DIST/Botched_Sync-$VERSION-$ARCH.AppImage"
export OUTPUT="$LDAI_OUTPUT"
mkdir -p "$DIST"
cd "$WORK"
"$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/botched-sync" --executable "$APPDIR/usr/bin/zunecheck" "${extra[@]}" "${wayland_deps[@]}" \
    --desktop-file "$APPDIR/usr/share/applications/botched-sync.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/botched-sync.png" \
    --plugin qt --output appimage

cat <<EOF

Made $LDAI_OUTPUT

Give that one file to anyone. They:
  1. right-click it > Properties > allow running as a program
     (or: chmod +x $(basename "$LDAI_OUTPUT"))
  2. double-click it
First-time setup then walks them through everything, including the one-time
Zune USB rule (asks for their password).
EOF
