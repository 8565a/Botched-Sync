# Botched Sync (Android testing build): libzune + libusb for syncing a Zune plugged
# into the phone. Built only when Gradle is run with -PzuneUsb=true (see app/build.gradle.kts);
# LIBZUNE_DIR and LIBUSB_DIR point at clones of both (the android-testing workflow makes them).
cmake_minimum_required(VERSION 3.22)
project(botchedzune C)

set(LIBZUNE_DIR "$ENV{LIBZUNE_DIR}" CACHE PATH "libzune source")
set(LIBUSB_DIR "$ENV{LIBUSB_DIR}" CACHE PATH "libusb source")
if(NOT EXISTS "${LIBZUNE_DIR}/src/device.c" OR NOT EXISTS "${LIBUSB_DIR}/libusb/core.c")
    message(FATAL_ERROR "set LIBZUNE_DIR and LIBUSB_DIR to clones of libzune and libusb")
endif()

# ---- libusb (Linux usbfs backend, the way libusb's own Android build does it) ----
add_library(usb1 STATIC
    ${LIBUSB_DIR}/libusb/core.c ${LIBUSB_DIR}/libusb/descriptor.c ${LIBUSB_DIR}/libusb/hotplug.c
    ${LIBUSB_DIR}/libusb/io.c ${LIBUSB_DIR}/libusb/sync.c ${LIBUSB_DIR}/libusb/strerror.c
    ${LIBUSB_DIR}/libusb/os/linux_usbfs.c ${LIBUSB_DIR}/libusb/os/events_posix.c
    ${LIBUSB_DIR}/libusb/os/threads_posix.c ${LIBUSB_DIR}/libusb/os/linux_netlink.c)
target_include_directories(usb1 PRIVATE ${LIBUSB_DIR}/android ${LIBUSB_DIR}/libusb ${LIBUSB_DIR}/libusb/os
                                PUBLIC ${LIBUSB_DIR}/libusb)
target_compile_options(usb1 PRIVATE -Wno-unused-parameter -fvisibility=hidden)

# ---- libzune (its usb_libusb.c comes in through usb_android.c) ----
set(ZUNE_SOURCES device devinfo hd_artwork track video photo upload album playlist podcast
    audiobook spoken_inventory thumbnail zmdb zmdb_io podcast_state transcode util usb_recovery
    finalize vault search wiretap ptp mtp mtpz)
list(TRANSFORM ZUNE_SOURCES PREPEND "${LIBZUNE_DIR}/src/")
list(TRANSFORM ZUNE_SOURCES APPEND ".c")
add_library(zune STATIC ${ZUNE_SOURCES} usb_android.c gcrypt/gcrypt_shim.c)
set_target_properties(zune PROPERTIES C_STANDARD 99 C_EXTENSIONS ON)
# gcrypt/ first: the small stand-in for libgcrypt (gcrypt.h)
target_include_directories(zune PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/gcrypt ${LIBZUNE_DIR}/src
                                PUBLIC ${LIBZUNE_DIR}/include)
target_compile_options(zune PRIVATE -Wno-unused-parameter -Wno-deprecated-declarations -Wno-unused-function)
target_link_libraries(zune PUBLIC usb1)

# ---- what Kotlin loads ----
add_library(botchedzune SHARED zune_jni.c)
target_compile_definitions(botchedzune PRIVATE ZUNE_JNI_CLASS="${ZUNE_JNI_CLASS}")
target_link_libraries(botchedzune PRIVATE zune log)
