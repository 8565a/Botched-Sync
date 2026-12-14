#!/usr/bin/env bash
# zunesync setup: installs everything and builds the app. Safe to run again
# after downloading a newer version; it keeps your key file and settings.
#   1. build tools, Qt 6 and libzune's libraries (apt or pacman)
#   2. downloads and builds libzune next to this folder
#   3. USB rules so your account can talk to the Zune
#   4. Zune sign-in key file at ~/.mtpz-data (keeps yours if it exists)
#   5. Selawik font (Microsoft's free stand-in for the Zune's Segoe UI)
#   6. builds zunesync and zunecheck, and adds zunesync to your app menu
# Run it from anywhere:  bash setup.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PARENT="$(dirname "$HERE")"
LIBZUNE="$PARENT/libzune"
BUILD="$HERE/build"
KEYFILE="$HOME/.mtpz-data"
KEYURL="https://raw.githubusercontent.com/kbhomes/libmtp-zune/master/src/.mtpz-data"
FONTDIR="$HOME/.local/share/fonts/selawik"

say() { printf '\n==> %s\n' "$*"; }

say "1/6 installing build tools and Qt (asks for your password)"
if command -v apt >/dev/null 2>&1; then
    sudo apt update
    sudo apt install -y build-essential pkg-config git curl cmake \
        libusb-1.0-0-dev libgcrypt20-dev libavformat-dev libavcodec-dev libavutil-dev ffmpeg \
        qt6-base-dev qt6-declarative-dev \
        qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript \
        qml6-module-qtmultimedia qml6-module-qtquick-dialogs qml6-module-qtquick-controls \
        qml6-module-qtquick-templates qml6-module-qtquick-layouts qml6-module-qt-labs-folderlistmodel
    # libmpv plays the audio.
    sudo apt install -y libmpv-dev
    # TagLib for editing song info; the package name differs between releases.
    sudo apt install -y libtag-dev 2>/dev/null || sudo apt install -y libtag1-dev
    # Lightning boosts (Nostr Wallet Connect): websockets to the relay, OpenSSL for signing.
    sudo apt install -y qt6-websockets-dev libssl-dev
    # Audio playback backend; the package name differs between releases.
    sudo apt install -y qt6-ffmpeg-multimedia-plugin 2>/dev/null \
        || sudo apt install -y libqt6multimedia6 2>/dev/null || true
elif command -v pacman >/dev/null 2>&1; then
    sudo pacman -S --needed --noconfirm base-devel pkgconf git curl cmake libusb libgcrypt ffmpeg qt6-websockets openssl \
        qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg taglib mpv
else
    echo "Couldn't find apt or pacman. This setup supports Debian, Ubuntu and their relatives (apt) and Arch (pacman)." >&2
    exit 1
fi

say "2/6 getting and building libzune in $LIBZUNE"
if [ -d "$LIBZUNE/.git" ]; then
    git -C "$LIBZUNE" pull --ff-only
else
    git clone https://github.com/badgeromen/libzune.git "$LIBZUNE"
fi
make -C "$LIBZUNE"

say "3/6 installing USB rules"
sudo install -m 644 "$LIBZUNE/packaging/68-zuuned.rules" /etc/udev/rules.d/68-zuuned.rules
sudo install -m 644 "$LIBZUNE/packaging/68-zuuned.rules" /etc/udev/rules.d/72-zuuned.rules
sudo udevadm control --reload-rules

say "4/6 Zune sign-in key file"
if [ -s "$KEYFILE" ]; then
    echo "Keeping your existing $KEYFILE"
else
    TMP="$(mktemp)"
    curl --fail --location --silent --show-error --output "$TMP" "$KEYURL"
    LINES="$(grep -c . "$TMP" || true)"
    if [ "$LINES" -ne 5 ] || grep -qvE '^[0-9A-Fa-f]*$' "$TMP"; then
        rm -f "$TMP"
        echo "The downloaded key file doesn't look right (expected five lines of hex)." >&2
        echo "The upstream file may have moved; please open an issue." >&2
        exit 1
    fi
    install -m 600 "$TMP" "$KEYFILE"
    rm -f "$TMP"
    echo "Saved to $KEYFILE"
fi

say "5/6 Selawik font"
if fc-list | grep -qi selawik; then
    echo "Already installed"
else
    mkdir -p "$FONTDIR"
    got=0
    for f in selawk.ttf selawkl.ttf selawksl.ttf selawksb.ttf selawkb.ttf; do
        for branch in main master; do
            if curl --fail --location --silent --output "$FONTDIR/$f" \
                "https://raw.githubusercontent.com/microsoft/Selawik/$branch/fonts/ttf/$f"; then
                got=$((got + 1))
                break
            fi
            rm -f "$FONTDIR/$f"
        done
    done
    if [ "$got" -gt 0 ]; then
        fc-cache -f "$FONTDIR" >/dev/null
        echo "Installed $got Selawik font files"
    else
        echo "Couldn't download Selawik; the app will use Open Sans or your system font instead."
    fi
fi

# Oswald: the font of the Botched Sync wordmark.
OSWALD="$HOME/.local/share/fonts/oswald/Oswald.ttf"
if fc-list | grep -qi oswald; then
    echo "Oswald already installed"
else
    mkdir -p "$(dirname "$OSWALD")"
    if curl --fail --location --silent --output "$OSWALD" \
        "https://raw.githubusercontent.com/google/fonts/main/ofl/oswald/Oswald%5Bwght%5D.ttf"; then
        fc-cache -f "$(dirname "$OSWALD")" >/dev/null
        echo "Installed Oswald"
    else
        rm -f "$OSWALD"
        echo "Couldn't download Oswald; the wordmark will use a fallback font."
    fi
fi

say "6/6 building zunesync"
cmake -S "$HERE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DLIBZUNE_DIR="$LIBZUNE"
cmake --build "$BUILD" -j"$(nproc)"

# App menu entry with the Botched Sync icon (replaces the old "zunesync" entry).
for s in 48 64 128 256; do
    install -D -m 644 "$HERE/assets/botched-icon-$s.png" \
        "$HOME/.local/share/icons/hicolor/${s}x${s}/apps/botched-sync.png"
done
gtk-update-icon-cache -q "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
mkdir -p "$HOME/.local/share/applications"
rm -f "$HOME/.local/share/applications/zunesync.desktop"
cat > "$HOME/.local/share/applications/botched-sync.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=Botched Sync
Comment=Sync music, videos, podcasts and audiobooks to your Zune
Exec=$BUILD/zunesync
Icon=$HOME/.local/share/icons/hicolor/256x256/apps/botched-sync.png
Terminal=false
Categories=AudioVideo;Audio;Player;
StartupWMClass=zunesync
EOF
update-desktop-database "$HOME/.local/share/applications" 2>/dev/null || true

cat <<EOF

Done. Start it from your app menu (Botched Sync), or run:
  $BUILD/zunesync

The connection test is now at:
  $BUILD/zunecheck
EOF
