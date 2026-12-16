# Botched Sync

**A fun, social, self-hostable Zune syncing app.** Botched Sync brings back
the look of the original Zune desktop software on Linux, Windows and Mac. It's built with
social features and sharing in mind: you and your friends share music,
audiobooks and listen parties through a small server you run yourselves, and
an Android app takes your music, podcasts and audiobooks with you.

*Release: alpha 1.0.* Expect rough edges.

It's built on [libzune](https://github.com/badgeromen/libzune) and has been
used mostly with the Zune 30. Other Zunes that libzune supports should work too.

![Your music collection, with the Zune and the player along the bottom](docs/screenshots/collection.png)

| Squirt: friends' music and listen parties | Device: what's on your Zune |
| --- | --- |
| ![Squirt: a friend's songs you don't have yet, and the listen party panel](docs/screenshots/squirt.png) | ![Device: the Zune's storage, battery and songs](docs/screenshots/device.png) |

**Get it:** everything is on the [Releases](https://github.com/8565a/Botched-Sync/releases) page:

| For | Release | File |
| --- | --- | --- |
| Linux | Botched Sync for Linux (latest build) | `.AppImage` |
| Windows | Botched Sync for Windows (latest build) | `BotchedSync-Setup-….exe` |
| Mac (Apple Silicon) | Botched Sync for Mac (latest build) | `.dmg` |
| Android phone | Botched Sync for Android (latest build) | `.apk` |
| Your server | Botched Sync server (latest build) | `install-relay.sh` and friends |

Each one updates itself from its release. Install steps for each are below.

---

## What's in this repository

| Part | Folder | What it is |
| --- | --- | --- |
| **Computer app** | `app/`, `qml/` | The Botched Sync desktop app for Linux (Qt 6). Manages your collection and syncs to the Zune |
| **Server** | `server/` | The relay that lets friends share, plus an optional Matrix bot for album requests |
| **Phone app** | `android/` | Botched Sync for Android: joins your friend group to stream and listen along |
| Packaging | `packaging/`, `install.sh`, `uninstall.sh` | AppImage and .deb builders, installer and uninstaller |
| Windows | `windows/` | Windows build and installer; see `windows/README.md` |
| Mac | `packaging/make-mac.sh` | Mac app build (Apple Silicon) |

You only need the **computer app** to use your Zune. The server and the phone
app are for the social features.

---

## Features

**Your collection**
- Music by artists, albums, songs and genres, plus videos (movies, TV shows),
  podcasts and audiobooks, in the Zune look, with light and dark themes.
- Album art and artist pictures from MusicBrainz and the Cover Art Archive.
  TV and movie info from TheTVDB or TMDB if you add your own free API keys.
- Edit song info (saved as ID3v2.3 so the Zune reads it), playlists, ratings,
  Smart DJ style mixes, and Zune-style right-click menus. Shift-click and
  Ctrl-click select ranges or single items.
- Clean-up tools: merge duplicate artists and albums, find duplicate songs
  (it keeps the original studio album copy), and find live recordings.

**Your Zune**
- Sync all your music, only what you pick, or nothing automatically. It syncs
  when the Zune connects, or when you click "sync now".
- The first time a Zune connects, any songs on it that aren't in your
  collection are copied over. After that, songs you delete in the app come off
  the Zune too.
- Send videos (converted for the Zune), podcasts and audiobooks.
- Podcasts: the newest 3 (or 5) episodes of each show go on the Zune by
  themselves. Episodes you finish on the Zune come off it and are marked played.
- Audiobooks are converted ahead of time and split by chapter, so the Zune's
  next button skips chapters.
- Where you got to in podcasts and audiobooks on the Zune comes back to the
  computer (and your phone) when you plug it in. It only goes that way for
  now: the Zune can't be told a new place yet.
- See what's on the Zune by category (music, videos, podcasts, audiobooks,
  photos) and delete from it. A storage bar shows what uses the space.

**Podcasts**
- Search Apple's podcast directory or paste an RSS feed. Import and export OPML.
- New episodes download by themselves. Chapters, transcripts and show notes
  are supported (Podcasting 2.0).
- Optional Lightning boosts and value-for-value streaming through any
  Nostr Wallet Connect wallet. You can stream sats for episodes you finish on
  your Zune.

**Audiobooks**
- Any folder of files is one book, whatever's in it (MP3s, or one `.m4b` per
  chapter). A `.m4b` lying loose is a book of its own. CD1/Disc 2 folders join
  the book above them. `Author/Series/Book` folders give the series.
- A series shows as one tile; click it to pick the book, in series order.
- Covers from the book's folder or file, or find missing ones (Audible and Open
  Library), or pick your own picture.
- Edit a book's info (title, author, narrator, year, genre, series and book
  number, part numbers), saved into the files so other apps see it too.
- Resume where you left off, on the computer, your phone or (read back) your Zune.

**Jellyfin (optional)**
- Browse and play your Jellyfin movies and shows, with continue watching,
  resume, and mark as watched kept in sync with the server.
- Send Jellyfin episodes and movies to the Zune.

**Social (needs the server)**
- **Squirt:** share music with your friend group. Get everything a friend has,
  only what you pick, or nothing. A "songs you don't have" list shows what's
  new to you. Songs you delete never come back by themselves.
- Share audiobooks too. A book only comes over when you ask for it.
- **Listen parties:** listen to the same song at the same time as friends,
  from the computer or the phone.
- **Requests:** ask the group for an album or an artist, and others can +1 it.
  It also works from Matrix with the optional request bot.

**On your phone (Android, needs the server)**
- Stream your own and your friends' music, or save it to the phone to play
  offline. WMA songs are converted for the phone by your computer first.
- Podcasts: your shows come from your computer's subscriptions, episodes
  stream straight from each show's feed, and where you are and what you've
  played stay in step with the computer.
- Audiobooks: your computer's books, series and covers. Stream or save them,
  with speed control and 30-second skips. Your place in the book carries over
  between the phone, the computer and the Zune.
- Join or host listen parties. The app updates itself.

**Your year**
- A yearly wrapped of what you listened to and watched, from December 1 to
  November 30. It counts songs (played in the app and on the Zune), podcasts,
  audiobooks, and TV and movies, including everything watched on your Jellyfin
  account in any app.

---

## Install the computer app (Linux)

### Recommended: the AppImage

The AppImage is the whole app in one file. There's nothing to build, and it
doesn't change your system, apart from the one-time Zune USB access it asks
you about.

**What you need:** a 64-bit Linux from 2024 or newer, such as Ubuntu 24.04,
Linux Mint 22, Fedora 40, or current Arch. It's built on Ubuntu 24.04, so older
systems may not run it. Use **Build from source** below for those.

1. Open this repository's **Releases** page and download
   `Botched_Sync-<version>-x86_64.AppImage` from the newest release.
2. Make it runnable. In your file manager, right-click it → **Properties** →
   turn on **Allow executing file as program**. Or in a terminal:

   ```bash
   chmod +x ~/Downloads/Botched_Sync-*-x86_64.AppImage
   ```

3. Double-click it, or run `~/Downloads/Botched_Sync-*-x86_64.AppImage`.
4. The first time it opens, a short setup walks you through:
   - **Zune access:** lets your account talk to the Zune over USB. It asks for
     your password once. Unplug the Zune and plug it back in afterwards.
   - **Folders:** where your music, videos, podcasts and audiobooks live.
   - **Friend sync:** your name, picture, server, group code and password. You can skip it.
   - **Movie and TV info:** your TheTVDB and TMDB keys. Optional.
   - **Podcasts:** import an OPML file from another podcast app. Optional.
   - **Jellyfin:** sign in. You can skip it.
   - **Theme:** light or dark.

   You can run it again any time from Settings → about.
5. **Put it in your app menu:** Settings → about → **add to app launcher**. That
   copies the AppImage into `~/Applications`, so it keeps working after you
   delete the download, and adds Botched Sync to your app menu with its icon.

The Zune sign-in key file (`~/.mtpz-data`) is downloaded by itself the first
time the app starts.

**If it doesn't open:** AppImages need FUSE 2. Install it with
`sudo apt install libfuse2t64` on Ubuntu 24.04 and newer (`libfuse2` on older
Debian-based systems), or `sudo pacman -S fuse2` on Arch.

**Updates happen by themselves.** About a minute after it opens, and every 6
hours, the AppImage checks this repository's Releases for a newer build,
downloads it in the background and swaps it in place of its own file. The new
version starts the next time you open Botched Sync, or right away with
Settings → about → **restart now**. Your settings, collection and Zune key are
kept. You can turn this off, or check by hand, in Settings → about → updates.

### Build from source

For other Linux systems, or if you want to change the code. **What you need:**
Ubuntu or Debian (or a relative such as Linux Mint or Pop!_OS), or Arch. The
setup script installs everything else.

```bash
mkdir -p ~/zune && cd ~/zune
git clone https://github.com/8565a/Botched-Sync.git zunesync
bash zunesync/setup.sh
```

`setup.sh` asks for your password once, then:

1. installs build tools, Qt 6, mpv, FFmpeg, TagLib and libusb;
2. downloads and builds libzune next to it (`~/zune/libzune`);
3. installs USB rules so your account can talk to the Zune (unplug and replug it afterwards);
4. downloads the Zune sign-in key file to `~/.mtpz-data`;
5. installs the Selawik font (a free stand-in for the Zune's Segoe UI) and Oswald;
6. builds Botched Sync and adds it to your app menu.

Then start **Botched Sync** from your app menu. The same first-time setup runs.

**Update a source build:**

```bash
cd ~/zune/zunesync && git pull && bash setup.sh
```

**Other packages you can make from the source:**

- **Your own AppImage:** `bash packaging/make-appimage.sh` makes
  `dist/Botched_Sync-<version>-x86_64.AppImage`.
- **.deb package:** `bash packaging/make-deb.sh` makes `dist/botched-sync_<version>_amd64.deb`.
  Install it with `sudo apt install ./dist/botched-sync_*.deb`. Use the `./`,
  or apt looks it up by name.

### Uninstall

**AppImage:** Settings → about → **remove from app launcher**, then delete the
AppImage (`~/Applications/BotchedSync.AppImage` and any copy in Downloads).
Your settings and app data stay in `~/.config/zunesync`, `~/.local/share/zunesync`
and `~/.cache/zunesync` until you delete those folders too. Your music isn't touched.

**Source build:**

```bash
bash ~/zune/zunesync/uninstall.sh
```

It removes the app, its settings and data, the Zune USB rules and the key file.
It can also remove the build libraries, but only ones nothing else on your
system uses. The options to keep some of it (`--keep-data`, `--keep-source`, and
so on) are listed at the top of `uninstall.sh`.

### Troubleshooting

- **The Zune isn't found:** unplug it and plug it back in after the first setup,
  because the USB rules only apply to new connections. If it still isn't found,
  run the first-time setup again (Settings → about). Its "Zune access" step
  sets up the USB rules for you.
- **"Couldn't sign in to the Zune":** the key file `~/.mtpz-data` is missing.
  The app downloads it when it starts, so check that you're online and restart
  it. On a source build, `bash setup.sh` gets it too.
- **Something looks wrong after an update of a source build:** run
  `bash setup.sh` again. It's always safe.

---

## Install on Windows

1. From **Botched Sync for Windows (latest build)** on the Releases page,
   download `BotchedSync-Setup-….exe` and run it.
2. At the end it opens Zadig, which gives the Zune the driver it needs. Plug in
   the Zune, then in Zadig choose Options → **List All Devices**, pick the Zune,
   make sure the box right of the green arrow says **WinUSB**, and press
   **Replace Driver**. Unplug and replug the Zune.
3. Start Botched Sync. First-time setup walks through the rest.

The Windows app updates itself. More detail (and how to undo the driver) is in
[`windows/README.md`](windows/README.md).

---

## Install on Mac

1. From **Botched Sync for Mac (latest build)** on the Releases page, download
   the `.dmg` (Apple Silicon: M1 and newer), open it and drag Botched Sync into
   Applications.
2. The first time, right-click Botched Sync and choose **Open** (it isn't
   signed with an Apple developer ID). If macOS still refuses, use System
   Settings → Privacy & Security → **Open Anyway**.

No driver is needed. The Mac app updates itself. The Zune connection on a Mac
hasn't been tried much yet.

---

## Set up the server (for the social features)

The relay is a tiny Python program that passes messages between the people in
your group. It never stores music: songs go straight from one person's computer
to another's while both are online.

**What you need:** a small Linux server (Ubuntu or Debian) and a domain name
pointing at it, for example `sync.example.com`. Then:

```bash
scp server/install-relay.sh root@YOUR-SERVER:
ssh root@YOUR-SERVER
sudo bash install-relay.sh sync.example.com
```

That installs the relay as a service and sets up HTTPS for you. It works with
Caddy or nginx if one is already there, and installs Caddy if not.

Then, in Botched Sync on each computer, go to **Settings → music → friend sync**:

1. **server address:** `wss://sync.example.com`
2. **group code:** one person clicks **make a new code** and sends it to the others
3. **password:** only if you set one on the server
4. your **name** and a **picture**, so friends know who you are

Everyone with the same server and group code is in the same group. The
**squirt** and **requests** tabs show up once friend sync is set up.

For a by-hand install and all the server settings, see
[`server/README.md`](server/README.md).

---

## Set up the Matrix request bot (optional)

If your group chats on [Matrix](https://matrix.org), the request bot lets
people ask for albums and artists right from a chat room. It lives in an
invite-only **Music Requests** room. It checks everyone's album lists on the
relay, says who already has the album, or adds the album to the **requests**
tab in Botched Sync. Later it posts in the room when someone adds the album.

**In the room, people type:**

| Command | What it does |
| --- | --- |
| `request <album>` | Ask for an album. Also `request <album> by <artist>` or `request <artist> - <album>` |
| `artist <name>` | Ask for anything by an artist. The bot posts the artist's picture |
| `+1 <number>` or `me too <number>` | Back someone else's request. More +1s move it up the list |
| `-1 <number>` | Take your +1 back |

**What you need:**

- The relay, installed on the same server (see above).
- A Synapse Matrix server, run with `docker compose` from `/opt/matrix`. If yours
  is in another folder, put `MATRIX_DIR=/path/to/it` in front of the command below.
- Your group code from Botched Sync (Settings → music → friend sync).

**Install it:** on the server, from a copy of this repository:

```bash
sudo bash server/matrix-music-bot.sh
```

It asks for:

1. your Matrix server's address, for example `https://matrix.example.com`;
2. your own Matrix ID, for example `@you:example.com` (you become the room's admin);
3. your group code.

Then it makes a `@music` bot account and the **Music Requests** room. It runs
the bot as the `music-bot` service, which starts again by itself after a reboot.
It's safe to run again, for example to update the bot.

**Get your friends in the room:** each person puts their own Matrix ID in
Botched Sync under Settings → music → friend sync. The bot then invites
everyone in the friend group to the room by itself.

**Check it:** `systemctl status music-bot` should say "active (running)", and
`journalctl -u music-bot -f` shows what it's doing.

---

## Install the phone app (Android)

The phone app joins your friend group (it needs the server and your computer).
You get your music, your friends' music, your podcasts and your audiobooks,
streamed or saved for offline, and listen parties. It doesn't sync a Zune.

**Get the APK:** open this repository's **Releases** page, find **Botched Sync
for Android (latest build)**, and tap the `.apk` on your phone. Android asks
once to allow installs from your browser. It needs Android 8.0 or newer. After
that the app tells you when there's a new version and installs it for you.

(**Botched Sync for Android: testing** is a separate build for trying a Zune
plugged into the phone over USB. Most people want the latest build.)

**Join your group:**

1. On the computer, open **Settings → music → friend sync** and choose
   **show pairing code**. A QR code appears.
2. On the phone, open Botched Sync and choose **scan pairing code**. That's it:
   the server, group code and password come from the QR code.

You can also type the server address, group code and password in by hand.

**Build it yourself:** you need JDK 17 and the Android SDK (Android Studio has both).

```bash
gradle -p android assembleRelease
# the APK: android/app/build/outputs/apk/release/app-release.apk
```

To sign it with your own key, set `BOTCHED_KEYSTORE` (path to a keystore whose
key alias is `botched`) and `BOTCHED_KEYSTORE_PASSWORD` before building. On GitHub, add the keystore
(base64) and its password as the `ANDROID_KEYSTORE_B64` and
`ANDROID_KEYSTORE_PASSWORD` repository secrets. Without a key, every build is
signed with a throwaway key, and Android makes you uninstall before you can
update.

---

## Optional extras

All of these are off until you add your own details in Settings. Nothing is
built in.

| Extra | Where | What you add |
| --- | --- | --- |
| TV and movie info | Settings → videos | Free API keys from [TheTVDB](https://thetvdb.com/api-information) and/or [TMDB](https://www.themoviedb.org/settings/api) |
| Jellyfin | Settings → jellyfin | Your server address, user name and password (only a sign-in token is kept, never the password) |
| Lightning boosts and streaming | Settings → podcasts | A Nostr Wallet Connect code from a wallet that supports it (for example Alby Hub). Set a budget in the wallet |
| Matrix requests | server + Settings → music | The request bot on your server, and your Matrix ID in friend sync |

---

## Building by hand (developers)

```bash
# libzune next to this folder: ../libzune (setup.sh does this)
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/zunesync
```

It needs Qt 6 (Quick, Multimedia, WebSockets), libmpv, TagLib,
OpenSSL, libusb-1.0, libgcrypt and FFmpeg. `tools/zunecheck.c` is a small
command-line check that connects to a Zune and reads it.

---

## Credits

- [libzune](https://github.com/badgeromen/libzune) does all the talking to the Zune.
- The Zune sign-in key file comes from [libmtp-zune](https://github.com/kbhomes/libmtp-zune).
- Fonts: Selawik (Microsoft) and Oswald, both under the SIL Open Font License.
- Artwork and info: MusicBrainz, Cover Art Archive, Wikidata and Wikimedia
  Commons, Open Library, Audible's catalog, Apple's podcast directory, and
  TheTVDB and TMDB with your own keys.

Zune is a trademark of Microsoft. This project isn't affiliated with or
endorsed by Microsoft.

## License

GPL-3.0-or-later.
