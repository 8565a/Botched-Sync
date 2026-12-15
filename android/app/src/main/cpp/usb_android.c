/* Botched Sync (Android testing build) — libzune's libusb backend, opened from the
 * descriptor Android gave us instead of by searching the USB bus (which apps can't).
 * Everything else is libzune's own usb_libusb.c.
 * License: GPL-3.0-or-later */
#include <libusb.h>

extern int botched_android_usb_fd;

static libusb_device_handle *botched_open_from_fd(libusb_context *ctx, uint16_t vid, uint16_t pid)
{
    (void)vid; (void)pid;
    libusb_device_handle *h = NULL;
    if (botched_android_usb_fd < 0)
        return NULL;
    if (libusb_wrap_sys_device(ctx, (intptr_t)botched_android_usb_fd, &h) != 0)
        return NULL;
    return h;
}

/* usb_libusb.c tries the Zune and the Zune HD in turn: both get the one plugged in. */
#define libusb_open_device_with_vid_pid botched_open_from_fd
#include "usb_libusb.c"
