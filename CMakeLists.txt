cmake_minimum_required(VERSION 3.21)
project(zunesync VERSION 1.0.0 LANGUAGES C CXX)
# What people see: the release name (packages use 1.0.0~alpha1).
set(BOTCHED_RELEASE "alpha 1.0")
set(BOTCHED_PACKAGE_VERSION "1.0.0~alpha1")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# libzune is cloned next to this folder. On Linux setup.sh builds it with its
# own Makefile; on Windows (MSYS2 UCRT64) it's built here from its sources,
# with small stand-ins for the few POSIX bits Windows lacks (windows/compat).
set(LIBZUNE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../libzune" CACHE PATH "libzune folder")
# On a Mac it's built here too, with the same USB code as Linux (libusb): libzune's
# own Mac build needs a separate signed driver that isn't part of it.
if(NOT WIN32 AND NOT APPLE AND NOT EXISTS "${LIBZUNE_DIR}/libzune.a")
    message(FATAL_ERROR "libzune.a not found in ${LIBZUNE_DIR}. Run setup.sh, or pass -DLIBZUNE_DIR=...")
endif()
if((WIN32 OR APPLE) AND NOT EXISTS "${LIBZUNE_DIR}/src/device.c")
    message(FATAL_ERROR "libzune's sources not found in ${LIBZUNE_DIR}. Clone https://github.com/badgeromen/libzune there.")
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Qml Quick Concurrent Network OpenGL WebSockets)
find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(ZUNEDEPS REQUIRED IMPORTED_TARGET
    libusb-1.0 libgcrypt libavformat libavcodec libavutil)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib)   # editing song info
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)         # audio playback
pkg_check_modules(CRYPTO REQUIRED IMPORTED_TARGET libcrypto) # Lightning boosts: signing (OpenSSL)

# MSYS2: some .pc files (mpv's) give MSYS-style paths like /ucrt64/include,
# which the Windows CMake can't use. Turn them into real Windows paths.
if(WIN32)
    execute_process(COMMAND cygpath -m / OUTPUT_VARIABLE MSYS_ROOT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(MSYS_ROOT)
        string(REGEX REPLACE "/$" "" MSYS_ROOT "${MSYS_ROOT}")
        foreach(t PkgConfig::ZUNEDEPS PkgConfig::TAGLIB PkgConfig::MPV PkgConfig::CRYPTO)
            foreach(prop INTERFACE_INCLUDE_DIRECTORIES INTERFACE_LINK_DIRECTORIES INTERFACE_LINK_LIBRARIES INTERFACE_LINK_OPTIONS)
                get_target_property(v ${t} ${prop})
                if(v)
                    list(TRANSFORM v REPLACE "^/(ucrt64|mingw64|clang64|usr)/" "${MSYS_ROOT}/\\1/")
                    list(TRANSFORM v REPLACE "^-L/(ucrt64|mingw64|clang64|usr)/" "-L${MSYS_ROOT}/\\1/")
                    set_target_properties(${t} PROPERTIES ${prop} "${v}")
                endif()
            endforeach()
        endforeach()
    endif()
endif()

if(WIN32)
    # The same files libzune's Makefile builds on Linux.
    set(LIBZUNE_SOURCES device devinfo hd_artwork track video photo upload album playlist podcast
        audiobook spoken_inventory thumbnail zmdb zmdb_io podcast_state transcode util usb_recovery
        finalize vault search wiretap ptp mtp mtpz usb_libusb)
    list(TRANSFORM LIBZUNE_SOURCES PREPEND "${LIBZUNE_DIR}/src/")
    list(TRANSFORM LIBZUNE_SOURCES APPEND ".c")
    add_library(libzune STATIC ${LIBZUNE_SOURCES} windows/compat/zune_win32.c)
    set_target_properties(libzune PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
    target_include_directories(libzune BEFORE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/windows/compat")
    target_include_directories(libzune PRIVATE "${LIBZUNE_DIR}/src" PUBLIC "${LIBZUNE_DIR}/include")
    target_compile_definitions(libzune PRIVATE _GNU_SOURCE USE_LIBAV)
    target_compile_options(libzune PRIVATE -include "${CMAKE_CURRENT_SOURCE_DIR}/windows/compat/zune_win32.h"
                           -Wno-unused-parameter -Wno-format)
    find_library(SYSTRE_LIB NAMES systre REQUIRED)   # POSIX regex for Windows (MSYS2 libsystre)
    target_link_libraries(libzune PUBLIC PkgConfig::ZUNEDEPS ${SYSTRE_LIB} Threads::Threads)
elseif(APPLE)
    set(LIBZUNE_SOURCES device devinfo hd_artwork track video photo upload album playlist podcast
        audiobook spoken_inventory thumbnail zmdb zmdb_io podcast_state transcode util usb_recovery
        finalize vault search wiretap ptp mtp mtpz usb_libusb)
    list(TRANSFORM LIBZUNE_SOURCES PREPEND "${LIBZUNE_DIR}/src/")
    list(TRANSFORM LIBZUNE_SOURCES APPEND ".c")
    add_library(libzune STATIC ${LIBZUNE_SOURCES})
    set_target_properties(libzune PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
    target_include_directories(libzune PRIVATE "${LIBZUNE_DIR}/src" PUBLIC "${LIBZUNE_DIR}/include")
    if(EXISTS "${LIBZUNE_DIR}/vendor/ffmpeg-include")
        target_include_directories(libzune PRIVATE "${LIBZUNE_DIR}/vendor/ffmpeg-include")
    endif()
    target_compile_definitions(libzune PRIVATE USE_LIBAV)
    target_compile_options(libzune PRIVATE -Wno-unused-parameter -Wno-deprecated-declarations)
    target_link_libraries(libzune PUBLIC PkgConfig::ZUNEDEPS Threads::Threads)
else()
    add_library(libzune STATIC IMPORTED)
    set_target_properties(libzune PROPERTIES
        IMPORTED_LOCATION "${LIBZUNE_DIR}/libzune.a"
        INTERFACE_INCLUDE_DIRECTORIES "${LIBZUNE_DIR}/include")
    target_link_libraries(libzune INTERFACE PkgConfig::ZUNEDEPS Threads::Threads m)
endif()

# ---- the app ----
qt_add_executable(zunesync
    app/main.cpp
    app/library.h app/library.cpp
    app/device.h app/device.cpp
    app/firmware.h app/firmware.cpp
    app/firmwareplan.h app/firmwareplan.cpp app/firmwarecatalog.h
    app/cabfiles.h app/cabfiles.cpp
    app/zunerestore.h app/zunerestore.c
    app/zunespots.h app/zunespots.c
    app/zunereset.h app/zunereset.c
    app/zunedrivercheck.h app/zunedrivercheck.cpp
    app/podcasts.h app/podcasts.cpp
    app/phonepodcasts.h app/phonepodcasts.cpp
    app/phonebooks.h app/phonebooks.cpp
    app/player.h app/player.cpp
    app/artfinder.h app/artfinder.cpp
    app/analyzer.h app/analyzer.cpp
    app/mpvvideo.h app/mpvvideo.cpp
    app/jellyfin.h app/jellyfin.cpp
    app/nostrcrypto.h app/nostrcrypto.cpp
    app/wallet.h app/wallet.cpp
    app/friendsync.h app/friendsync.cpp app/qrcode.h
    app/listenparty.h app/listenparty.cpp
    app/watchparty.h app/watchparty.cpp
    app/background.h app/background.cpp
    app/zuneprep.h app/zuneprep.cpp
    app/playstats.h app/playstats.cpp
    app/updater.h app/updater.cpp
)
qt_add_resources(zunesync "qml"
    PREFIX "/"
    FILES
        qml/Main.qml
        qml/Pivot.qml
        qml/LinkText.qml
        qml/ColumnHeader.qml
        qml/ZuneButton.qml
        qml/AlbumArt.qml
        qml/NameList.qml
        qml/AlbumGrid.qml
        qml/AudiobookView.qml
        qml/SongList.qml
        qml/SearchBox.qml
        qml/GenreDialog.qml
        qml/TagFixDialog.qml
        qml/ZuneDriverSteps.qml
        qml/ZuneDriverDialog.qml
        qml/MusicView.qml
        qml/MediaView.qml
        qml/StorageBar.qml
        qml/DeviceBadge.qml
        qml/TransportBar.qml
        qml/NowPlaying.qml
        qml/DeviceView.qml
        qml/QuickplayView.qml
        qml/SettingsView.qml
        qml/MenuPanel.qml
        qml/ZuneMenu.qml
        qml/DialogButton.qml
        qml/EditField.qml
        qml/ConfirmDialog.qml
        qml/PromptDialog.qml
        qml/EditDialog.qml
        qml/EpisodeView.qml
        qml/FriendsView.qml
        qml/RequestsView.qml
        qml/PropertiesDialog.qml
        qml/PodcastView.qml
        qml/SearchDialog.qml
        qml/Wordmark.qml
        qml/ModeToggle.qml
        qml/ArtDialog.qml qml/BookCoverDialog.qml qml/BookEditDialog.qml
        qml/MixTile.qml
        qml/VolumeControl.qml
        qml/VideoView.qml
        qml/VideoLibrary.qml
        qml/JellyfinView.qml
        qml/FirstRunSetup.qml
        qml/DuplicatesDialog.qml
        qml/LiveDialog.qml
        qml/WrappedView.qml
        qml/RestoreDialog.qml
        assets/botched-mark.png
        assets/botched-mark-small.png
        assets/botched-icon-256.png
)
# When this copy was built (the AppImage updater compares it with GitHub's newest build).
string(TIMESTAMP BOTCHED_BUILD_TIME "%Y-%m-%dT%H:%M:%SZ" UTC)
# ...and which commit it was built from (GitHub's builds label the AppImage with it).
set(BOTCHED_COMMIT "$ENV{GITHUB_SHA}")
if(NOT BOTCHED_COMMIT)
    execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
                    OUTPUT_VARIABLE BOTCHED_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
target_compile_definitions(zunesync PRIVATE BOTCHED_BUILD_TIME="${BOTCHED_BUILD_TIME}" BOTCHED_COMMIT="${BOTCHED_COMMIT}")

# libmspack's cab reader, for taking firmware files out of Microsoft's packages.
add_library(mspack_cab STATIC
    third_party/libmspack/cabd.c third_party/libmspack/lzxd.c third_party/libmspack/mszipd.c
    third_party/libmspack/qtmd.c third_party/libmspack/system.c)
target_include_directories(mspack_cab PRIVATE third_party/libmspack)
# Only cabfiles.cpp sees libmspack's headers (its system.h / macros.h names are too common).
set_source_files_properties(app/cabfiles.cpp PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libmspack")
target_compile_definitions(mspack_cab PRIVATE HAVE_INTTYPES_H HAVE_LIMITS_H HAVE_STDLIB_H HAVE_STRING_H)
set_target_properties(mspack_cab PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_link_libraries(zunesync PRIVATE mspack_cab)
target_link_libraries(zunesync PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Qml Qt6::Quick Qt6::Concurrent Qt6::Network Qt6::OpenGL Qt6::WebSockets
    PkgConfig::TAGLIB PkgConfig::MPV PkgConfig::CRYPTO libzune)
# Firmware restore (app/zunerestore.c) talks PTP through libzune's own session,
# so it needs libzune's internal headers (for that one file only).
set_source_files_properties(app/zunerestore.c app/zunespots.c app/zunereset.c PROPERTIES
    INCLUDE_DIRECTORIES "${LIBZUNE_DIR}/src;${LIBZUNE_DIR}/include"
    COMPILE_DEFINITIONS _GNU_SOURCE)
if(WIN32)
    set_source_files_properties(app/zunerestore.c app/zunespots.c app/zunereset.c PROPERTIES COMPILE_OPTIONS
        "-include;${CMAKE_CURRENT_SOURCE_DIR}/windows/compat/zune_win32.h;-I${CMAKE_CURRENT_SOURCE_DIR}/windows/compat")
endif()
if(WIN32)
    # A normal window app (no console), named BotchedSync.exe, with its icon,
    # UTF-8 file names and version info.
    target_sources(zunesync PRIVATE windows/botched-sync.rc)
    set_target_properties(zunesync PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME BotchedSync)
endif()
if(APPLE)
    # A Mac app: BotchedSync.app (packaging/make-mac.sh names it "Botched Sync.app").
    set_target_properties(zunesync PROPERTIES
        MACOSX_BUNDLE ON
        OUTPUT_NAME BotchedSync
        MACOSX_BUNDLE_BUNDLE_NAME "Botched Sync"
        MACOSX_BUNDLE_GUI_IDENTIFIER app.botchedsync
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE botched-sync.icns)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/botched-sync.icns")   # made by packaging/make-mac.sh
        target_sources(zunesync PRIVATE assets/botched-sync.icns)
        set_source_files_properties(assets/botched-sync.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    endif()
endif()

# ---- step one's connection test ----
add_executable(zunecheck tools/zunecheck.c)
set_target_properties(zunecheck PROPERTIES C_STANDARD 99)
target_link_libraries(zunecheck PRIVATE libzune)
