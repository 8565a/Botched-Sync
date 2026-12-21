/*
 * zunereset — erase everything on a Zune, back to empty ("factory reset" in
 * settings): songs, videos, pictures, podcasts, audiobooks, playlists.
 *
 * Uses the Zune's own MTP storage format (FormatStore, 0x100F) when it offers
 * it, which is what a fresh Zune comes with; otherwise asks it to delete every
 * object (DeleteObject 0xFFFFFFFF). Only the media storage: the firmware lives
 * on its own partition and isn't touched, so the Zune still starts.
 * License: GPL-3.0-or-later (uses libzune's PTP layer).
 */
#ifndef ZUNESYNC_ZUNERESET_H
#define ZUNESYNC_ZUNERESET_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ZuneDevice;

enum {
    ZRESET_FORMATTED = 1,      /* storage formatted */
    ZRESET_DELETED_ALL = 2,    /* every object deleted */
    ZRESET_FAILED = -1,
    ZRESET_NOT_OFFERED = -2,   /* the Zune offers neither */
};

/* Erases the Zune's media storage. Returns one of the above; err gets a
 * plain-English reason on failure. Afterwards the caller should drop the
 * connection: the Zune rebuilds its library. */
int zreset_erase(struct ZuneDevice *dev, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif
#endif
