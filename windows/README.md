# Botched Sync on Windows

**Get the installer:** on GitHub, open the repo's **Actions** tab, pick the latest
green **Windows build** run, and download **BotchedSync-Windows** under Artifacts
(a zip with `BotchedSync-Setup-<version>.exe`). Tags like `v0.3.0` also put it on
the Releases page.

**Install:** run the setup, then let it open Zadig at the end (or later from the
Start menu: Botched Sync > Zune driver setup):

1. Plug in the Zune.
2. In Zadig: Options > **List All Devices**, pick the Zune.
3. The box right of the green arrow must say **WinUSB**; press **Replace Driver**
   (or Install Driver).
4. Unplug and replug the Zune.

Then start Botched Sync; first-time setup walks through the rest. It downloads
the Zune sign-in key (`%USERPROFILE%\.mtpz-data`) by itself.

To undo the driver (so Microsoft's Zune software sees the Zune again): Device
Manager > right-click the Zune > Uninstall device, tick "delete the driver",
replug.

## How the Windows build works

- Toolchain: MSYS2 UCRT64 (mingw-w64 GCC, Qt 6, mpv, FFmpeg, TagLib, libusb,
  libgcrypt, OpenSSL from pacman). `windows/build.sh` builds, gathers DLLs
  (windeployqt + every /ucrt64/bin DLL found by ldd), copies ffmpeg/ffprobe and
  Zadig, and runs NSIS (`windows/installer.nsi`).
- libzune is compiled straight from its sources by CMakeLists.txt (no changes
  to libzune). The few POSIX pieces Windows lacks come from `windows/compat`:
  posix_spawn/waitpid (CreateProcess), mkstemps, O_CLOEXEC → O_BINARY (binary
  file opens), "/dev/null" → NUL, access() without the execute bit; POSIX
  regex from libsystre; clock_gettime from winpthreads.
- `windows/botched-sync.manifest` makes UTF-8 the program's code page, so the
  plain C file calls in libzune, TagLib and FFmpeg handle any file name.
- At start-up (main.cpp) the app sets HOME (for the key), TMPDIR (drive-less,
  because libzune wants a path starting with "/") and ZUNE_FFMPEG/ZUNE_FFPROBE.
- The Zune talks through libusb, which needs the WinUSB driver: that's what
  Zadig installs.

Build by hand: install MSYS2, open "MSYS2 UCRT64", then

    git clone https://github.com/8565a/Botched-Sync.git zunesync
    git clone https://github.com/badgeromen/libzune.git libzune
    bash zunesync/windows/build.sh --deps

(NSIS for the installer: `winget install NSIS.NSIS`.)
