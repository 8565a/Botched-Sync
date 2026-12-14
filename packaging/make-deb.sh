#!/usr/bin/env bash
# Builds an installable Botched Sync package (.deb) for Ubuntu / Debian / Mint / Pop!_OS.
# Run it on a computer that has already run setup.sh once (that installs the
# build tools and builds libzune):
#     bash ~/zune/zunesync/packaging/make-deb.sh
# It writes ~/zune/zunesync/dist/botched-sync_<version>_<arch>.deb.
#
# Anyone can then install it with:
#     sudo apt install ./botched-sync_<version>_<arch>.deb
# apt pulls in everything it needs. The first time Botched Sync opens it fetches
# the Zune sign-in key and walks through first-time setup (folders, friend
# sync, cover keys, podcasts, Jellyfin, theme).
#
# The package is built against this computer's libraries, so give it to people
# on the same release (or newer) of the same distribution. Other Linuxes: setup.sh.
# License: GPL-3.0-or-later
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
LIBZUNE="${LIBZUNE_DIR:-$(dirname "$HERE")/libzune}"
BUILD="$HERE/build-release"
DIST="$HERE/dist"
say() { printf '\n==> %s\n' "$*"; }

command -v dpkg-deb >/dev/null || { echo "dpkg-deb not found: this makes Debian/Ubuntu packages only." >&2; exit 1; }
[ -f "$LIBZUNE/libzune.a" ] || { echo "libzune isn't built at $LIBZUNE. Run setup.sh first." >&2; exit 1; }

VERSION="$(sed -n 's/^set(BOTCHED_PACKAGE_VERSION "\(.*\)")/\1/p' "$HERE/CMakeLists.txt")"
ARCH="$(dpkg --print-architecture)"
NAME="botched-sync_${VERSION}_${ARCH}"

say "1/4 building Botched Sync $VERSION (release build)"
cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DLIBZUNE_DIR="$LIBZUNE" >/dev/null
cmake --build "$BUILD" -j"$(nproc)"

say "2/4 laying out the package"
STAGE="$(mktemp -d)/$NAME"
trap 'rm -rf "$(dirname "$STAGE")"' EXIT
install -D -m 755 "$BUILD/zunesync" "$STAGE/usr/bin/botched-sync"
install -D -m 755 "$BUILD/zunecheck" "$STAGE/usr/bin/zunecheck"
strip "$STAGE/usr/bin/botched-sync" "$STAGE/usr/bin/zunecheck" 2>/dev/null || true
for s in 48 64 128 256; do
    install -D -m 644 "$HERE/assets/botched-icon-$s.png" "$STAGE/usr/share/icons/hicolor/${s}x${s}/apps/botched-sync.png"
done
install -d "$STAGE/usr/share/applications"
cat > "$STAGE/usr/share/applications/botched-sync.desktop" <<'EOF'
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
# USB rules so the person at the computer can use the Zune (same file twice, as libzune says).
install -D -m 644 "$LIBZUNE/packaging/68-zuuned.rules" "$STAGE/usr/lib/udev/rules.d/68-zuuned.rules"
install -D -m 644 "$LIBZUNE/packaging/68-zuuned.rules" "$STAGE/usr/lib/udev/rules.d/72-zuuned.rules"
# Fonts (both under the SIL Open Font License): Selawik, the Zune look; Oswald, the wordmark.
fonts=0
for f in "$HOME"/.local/share/fonts/selawik/*.ttf "$HOME"/.local/share/fonts/oswald/*.ttf; do
    [ -f "$f" ] || continue
    install -D -m 644 "$f" "$STAGE/usr/share/fonts/truetype/botched-sync/$(basename "$f")"
    fonts=$((fonts + 1))
done
[ "$fonts" -gt 0 ] || echo "(Selawik/Oswald not found in ~/.local/share/fonts; the package will use system fonts. setup.sh fetches them.)"
install -d "$STAGE/usr/share/doc/botched-sync"
cat > "$STAGE/usr/share/doc/botched-sync/copyright" <<'EOF'
Botched Sync, built on libzune (https://github.com/badgeromen/libzune).
License: GPL-3.0-or-later. Full text: /usr/share/common-licenses/GPL-3
Fonts in /usr/share/fonts/truetype/botched-sync: Selawik (Microsoft) and
Oswald (Vernon Adams), SIL Open Font License 1.1.
The Zune sign-in key (~/.mtpz-data) is not included; the app fetches it from
the libmtp-zune project the first time it runs.
EOF

say "3/4 working out what it needs (Depends)"
declare -A pkgs=()
while read -r lib; do
    [ -n "$lib" ] || continue
    real="$(readlink -f "$lib")"
    owner="$(dpkg -S "$lib" 2>/dev/null || dpkg -S "$real" 2>/dev/null \
             || dpkg -S "/usr$lib" 2>/dev/null || dpkg -S "${real#/usr}" 2>/dev/null || true)"
    owner="${owner%%:*}"
    [ -n "$owner" ] && pkgs["$owner"]=1
done < <(ldd "$BUILD/zunesync" "$BUILD/zunecheck" | awk '/=> \//{print $3}' | sort -u)
# QML pieces are loaded at run time, so ldd can't see them.
for p in qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript \
         qml6-module-qtquick-dialogs qml6-module-qtquick-controls qml6-module-qtquick-templates \
         qml6-module-qtquick-layouts qml6-module-qt-labs-folderlistmodel qml6-module-qtqml-models \
         qt6-qpa-plugins qt6-image-formats-plugins; do
    dpkg -s "$p" >/dev/null 2>&1 && pkgs["$p"]=1
done
DEPENDS="$(printf '%s\n' "${!pkgs[@]}" | grep -v '^libc6$' | sort | paste -sd, - | sed 's/,/, /g')"
DEPENDS="libc6${DEPENDS:+, $DEPENDS}"
SIZE="$(du -sk "$STAGE/usr" | cut -f1)"

install -d "$STAGE/DEBIAN"
cat > "$STAGE/DEBIAN/control" <<EOF
Package: botched-sync
Version: $VERSION
Section: sound
Priority: optional
Architecture: $ARCH
Maintainer: Botched Sync contributors <noreply@localhost>
Installed-Size: $SIZE
Depends: $DEPENDS
Homepage: https://github.com/8565a/Botched-Sync
Description: Zune sync for Linux, with the look of the original Zune software
 Botched Sync manages music, videos, podcasts and audiobooks and syncs them to
 a Microsoft Zune. It also streams from Jellyfin, shares music with friends
 through a small relay server, and takes album requests through a Matrix bot.
EOF
cat > "$STAGE/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = configure ]; then
    udevadm control --reload-rules 2>/dev/null || true
    udevadm trigger --subsystem-match=usb --attr-match=idVendor=045e 2>/dev/null || true
    fc-cache -f /usr/share/fonts/truetype/botched-sync 2>/dev/null || true
    gtk-update-icon-cache -q /usr/share/icons/hicolor 2>/dev/null || true
    update-desktop-database -q /usr/share/applications 2>/dev/null || true
fi
EOF
cat > "$STAGE/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
udevadm control --reload-rules 2>/dev/null || true
fc-cache -f 2>/dev/null || true
update-desktop-database -q /usr/share/applications 2>/dev/null || true
EOF
chmod 755 "$STAGE/DEBIAN/postinst" "$STAGE/DEBIAN/postrm"

say "4/4 packing"
mkdir -p "$DIST"
dpkg-deb --build --root-owner-group "$STAGE" "$DIST/$NAME.deb" >/dev/null
cat <<EOF

Made $DIST/$NAME.deb

Install it (here or on a friend's computer) with:
  sudo apt install ./$NAME.deb

It needs: $DEPENDS
EOF
