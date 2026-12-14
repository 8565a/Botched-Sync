#!/usr/bin/env bash
# Installs or updates Botched Sync from ~/Downloads/botched-sync-latest.tar.gz:
#
#   mkdir -p ~/zune
#   cd ~/zune && tar xmzf ~/Downloads/botched-sync-latest.tar.gz \
#     && cmake -B ~/zune/zunesync/build ~/zune/zunesync && cmake --build ~/zune/zunesync/build
#
# The very first time (libzune not built yet) it runs setup.sh instead of the
# cmake lines: that installs what's needed (asks for your password), gets
# libzune, the Zune USB rules, the Zune key and fonts, builds the app and adds
# Botched Sync to your app menu.
#
#   bash install.sh                       uses ~/Downloads/botched-sync-latest.tar.gz
#   bash install.sh path/to/file.tar.gz   uses that file instead
#
# Settings, your library and the Zune key are kept. License: GPL-3.0-or-later
set -euo pipefail

PKG="${1:-$HOME/Downloads/botched-sync-latest.tar.gz}"
say() { printf '\n==> %s\n' "$*"; }

[ -f "$PKG" ] || { echo "Can't find $PKG (download botched-sync-latest.tar.gz first)." >&2; exit 1; }
# (asks tar for just that one file: a "grep -q" here stopped tar early and,
#  with pipefail, made every real download look wrong)
if ! tar tzf "$PKG" zunesync/setup.sh >/dev/null 2>&1; then
    echo "$PKG doesn't look like a Botched Sync download (no zunesync/setup.sh inside)." >&2
    exit 1
fi

mkdir -p ~/zune

if [ ! -f ~/zune/libzune/libzune.a ]; then
    say "first install: unpacking, then running setup"
    cd ~/zune && tar xmzf "$PKG"
    bash ~/zune/zunesync/setup.sh
else
    say "updating libzune"
    if [ -d ~/zune/libzune/.git ]; then
        git -C ~/zune/libzune pull --ff-only && make -C ~/zune/libzune \
            || say "couldn't update libzune (no internet?); building with the one you have"
    fi
    say "unpacking and building"
    cd ~/zune && tar xmzf "$PKG" && cmake -B ~/zune/zunesync/build ~/zune/zunesync && cmake --build ~/zune/zunesync/build
fi

say "Botched Sync is installed. Open it from your app menu."
