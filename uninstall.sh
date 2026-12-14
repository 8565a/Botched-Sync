#!/usr/bin/env bash
# Removes Botched Sync and everything Zune from this computer, completely:
#   - the program (the .deb package, or a setup.sh build)
#   - the whole ~/zune folder (Botched Sync, libzune, builds, anything else in it)
#   - its menu entry, icons, fonts and every Zune USB rule
#   - downloaded Botched Sync files in ~/Downloads (updates, .deb, installers)
#   - the C++ libraries setup.sh installed to build it (Qt 6, TagLib, mpv,
#     FFmpeg, libusb, libgcrypt, OpenSSL dev packages and Qt's QML modules).
#     Only ones nothing else on the computer needs: each is checked first, and
#     any another program depends on is kept and listed.
#   - everything it saved: settings, Jellyfin sign-in, library index, podcast and
#     audiobook info, friend-sync data, cached art and listen-party songs
#   - the Zune sign-in key (~/.mtpz-data)
# Your music, videos, podcasts and audiobooks are NOT touched (that includes
# songs copied from the Zune or from friends: they're in your collection).
#
#   bash uninstall.sh                 asks before removing anything
#   bash uninstall.sh --yes           no questions
#   bash uninstall.sh --keep-data     remove the program, keep settings and data
#   bash uninstall.sh --keep-source   leave the ~/zune folder
#   bash uninstall.sh --keep-fonts    leave the Selawik and Oswald fonts
#   bash uninstall.sh --keep-downloads  leave the files in ~/Downloads
#   bash uninstall.sh --keep-libraries  leave the C++ libraries
#   bash uninstall.sh --build-tools   also remove the general tools setup.sh put in
#                                     (build-essential, cmake, pkg-config, git, curl, ffmpeg)
# License: GPL-3.0-or-later
set -uo pipefail

YES=0; KEEP_DATA=0; KEEP_SOURCE=0; KEEP_FONTS=0; KEEP_DOWNLOADS=0; KEEP_LIBS=0; TOOLS=0
for a in "$@"; do
    case "$a" in
        -y|--yes) YES=1 ;;
        --keep-data) KEEP_DATA=1 ;;
        --keep-source) KEEP_SOURCE=1 ;;
        --keep-fonts) KEEP_FONTS=1 ;;
        --keep-downloads) KEEP_DOWNLOADS=1 ;;
        --keep-libraries) KEEP_LIBS=1 ;;
        --build-tools) TOOLS=1 ;;
        -h|--help) sed -n '2,30p' "$0"; exit 0 ;;
        *) echo "unknown option: $a (try --help)" >&2; exit 1 ;;
    esac
done

ZUNE_DIR="${ZUNE_DIR:-$HOME/zune}"
removed=()
say() { printf '%s\n' "$*"; }
gone() { removed+=("$1"); }
rmpath() {   # rmpath <path>: remove a file or folder if it's there
    local p="$1"
    [ -e "$p" ] || [ -L "$p" ] || return 0
    rm -rf -- "$p" && gone "$p"
}

# ---- what's here ----
deb=0
command -v dpkg >/dev/null 2>&1 && dpkg -s botched-sync >/dev/null 2>&1 && deb=1
running="$(pgrep -x zunesync 2>/dev/null; pgrep -x botched-sync 2>/dev/null)"
# Zune USB rules, whoever installed them (setup.sh, the .deb, by hand)
mapfile -t rules < <(ls /etc/udev/rules.d/*zune* /etc/udev/rules.d/*zuuned* 2>/dev/null | sort -u)
# The C++ libraries setup.sh installed (only the ones installed right now).
APT_LIBS=(libusb-1.0-0-dev libgcrypt20-dev libavformat-dev libavcodec-dev libavutil-dev
    qt6-base-dev qt6-declarative-dev qt6-websockets-dev libssl-dev libmpv-dev libtag-dev libtag1-dev
    qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtqml-workerscript qml6-module-qtmultimedia
    qml6-module-qtquick-dialogs qml6-module-qtquick-controls qml6-module-qtquick-templates
    qml6-module-qtquick-layouts qml6-module-qt-labs-folderlistmodel qt6-ffmpeg-multimedia-plugin)
APT_TOOLS=(build-essential cmake pkg-config git curl ffmpeg)
PAC_LIBS=(libusb libgcrypt qt6-websockets qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg taglib mpv)
PAC_TOOLS=(base-devel pkgconf git curl cmake ffmpeg)
libs=(); pm=""
if [ "$KEEP_LIBS" = 0 ]; then
    if command -v apt-get >/dev/null 2>&1; then
        pm=apt
        want=("${APT_LIBS[@]}"); [ "$TOOLS" = 1 ] && want+=("${APT_TOOLS[@]}")
        for p in "${want[@]}"; do
            dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q 'install ok installed' && libs+=("$p")
        done
    elif command -v pacman >/dev/null 2>&1; then
        pm=pacman
        want=("${PAC_LIBS[@]}"); [ "$TOOLS" = 1 ] && want+=("${PAC_TOOLS[@]}")
        for p in "${want[@]}"; do
            pacman -Q "$p" >/dev/null 2>&1 && libs+=("$p")
        done
    fi
fi

# Downloaded Botched Sync / Zune files
DL="${XDG_DOWNLOAD_DIR:-$HOME/Downloads}"
downloads=()
if [ "$KEEP_DOWNLOADS" = 0 ] && [ -d "$DL" ]; then
    mapfile -t downloads < <(find "$DL" -maxdepth 1 \( -iname 'botched-sync*' -o -iname 'botchedsync*' -o -iname '*zune*' \
        -o -iname 'install-relay.sh' -o -iname 'matrix-music-bot.sh' -o -iname 'uninstall.sh' \) 2>/dev/null | sort)
fi

say "This removes Botched Sync from this computer:"
[ "$deb" = 1 ] && say "  - the installed package (botched-sync)"
say "  - the menu entry, icons and Zune USB rules"
[ "$KEEP_FONTS" = 0 ] && say "  - the Selawik and Oswald fonts it installed"
if [ "$KEEP_SOURCE" = 0 ] && [ -d "$ZUNE_DIR" ]; then
    say "  - the whole $ZUNE_DIR folder ($(du -sh "$ZUNE_DIR" 2>/dev/null | cut -f1)), which holds:"
    ls -A "$ZUNE_DIR" 2>/dev/null | sed 's/^/        /'
fi
[ "${#rules[@]}" -gt 0 ] && printf '  - USB rule %s\n' "${rules[@]}"
if [ "${#downloads[@]}" -gt 0 ]; then
    say "  - these downloads:"
    printf '        %s\n' "${downloads[@]}"
fi
if [ "${#libs[@]}" -gt 0 ]; then
    say "  - the C++ libraries it was built with (any that another program needs are kept):"
    printf '%s\n' "${libs[@]}" | paste -sd' ' | fold -s -w 70 | sed 's/^/        /'
fi
[ "$KEEP_DATA" = 0 ] && say "  - its settings, sign-ins, library index, friend-sync data, caches and the Zune key (~/.mtpz-data)"
say "Your music, videos, podcasts and audiobooks stay where they are."
if [ "$YES" = 0 ]; then
    printf 'Go ahead? [y/N] '
    read -r answer
    case "$answer" in y|Y|yes|YES) ;; *) say "Nothing removed."; exit 0 ;; esac
fi

if [ -n "$running" ]; then
    say "Closing Botched Sync…"
    pkill -x zunesync 2>/dev/null; pkill -x botched-sync 2>/dev/null
    sleep 1
fi

# ---- the program ----
if [ "$deb" = 1 ]; then
    say "Removing the package (needs your password)…"
    sudo apt-get purge -y botched-sync && gone "package botched-sync"
fi

# Zune USB rules (setup.sh's and any others)
if [ "${#rules[@]}" -gt 0 ]; then
    for f in "${rules[@]}"; do
        sudo rm -f -- "$f" && gone "$f"
    done
    sudo udevadm control --reload-rules 2>/dev/null || true
fi
rmpath "$HOME/.local/share/applications/botched-sync.desktop"
rmpath "$HOME/.local/share/applications/zunesync.desktop"
for icon in "$HOME"/.local/share/icons/hicolor/*/apps/botched-sync.png; do
    rmpath "$icon"
done
gtk-update-icon-cache -q "$HOME/.local/share/icons/hicolor" 2>/dev/null || true
update-desktop-database -q "$HOME/.local/share/applications" 2>/dev/null || true

if [ "$KEEP_FONTS" = 0 ]; then
    rmpath "$HOME/.local/share/fonts/selawik"
    rmpath "$HOME/.local/share/fonts/oswald"
    fc-cache -f >/dev/null 2>&1 || true
fi

if [ "$KEEP_SOURCE" = 0 ]; then
    rmpath "$ZUNE_DIR"
fi
for d in "${downloads[@]}"; do
    rmpath "$d"
done

# ---- the C++ libraries ----
if [ "${#libs[@]}" -gt 0 ]; then
    say "Checking which libraries nothing else needs…"
    safe=(); kept=()
    for p in "${libs[@]}"; do
        if [ "$pm" = apt ]; then
            # Simulate removing it: safe only if nothing but itself (and other
            # packages on our own list) would go with it.
            others="$(apt-get -s remove "$p" 2>/dev/null | awk '/^Remv /{print $2}' \
                      | grep -vxF -f <(printf '%s\n' "${libs[@]}") || true)"
        else
            others="$(pacman -Rsp --print-format '%n' "$p" 2>/dev/null >/dev/null || echo needed)"
        fi
        if [ -z "$others" ]; then safe+=("$p"); else kept+=("$p"); fi
    done
    if [ "${#safe[@]}" -gt 0 ]; then
        say "Removing ${#safe[@]} libraries (needs your password)…"
        if [ "$pm" = apt ]; then
            sudo apt-get purge -y "${safe[@]}" && gone "libraries: ${safe[*]}"
            # Pieces those libraries pulled in that nothing uses any more.
            if [ "$YES" = 1 ]; then
                say "Leftover dependencies can be cleared with: sudo apt autoremove"
            else
                sudo apt-get autoremove --purge   # shows the list and asks
            fi
        else
            sudo pacman -Rns --noconfirm "${safe[@]}" && gone "libraries: ${safe[*]}"
        fi
    fi
    if [ "${#kept[@]}" -gt 0 ]; then
        say "Kept (other programs on this computer use them): ${kept[*]}"
    fi
fi

# ---- what it saved ----
if [ "$KEEP_DATA" = 0 ]; then
    rmpath "${XDG_CONFIG_HOME:-$HOME/.config}/zunesync"
    rmpath "${XDG_DATA_HOME:-$HOME/.local/share}/zunesync"
    rmpath "${XDG_CACHE_HOME:-$HOME/.cache}/zunesync"
    rmpath "$HOME/.mtpz-data"
fi

# ---- done ----
if [ "${#removed[@]}" -eq 0 ]; then
    say "Botched Sync wasn't found on this computer; nothing to remove."
else
    say ""
    say "Removed:"
    printf '  %s\n' "${removed[@]}"
    say ""
    say "Botched Sync and the Zune files are gone. Your media folders weren't touched."
    say "If friends had you in their group, they can remove you from their friends list."
fi
