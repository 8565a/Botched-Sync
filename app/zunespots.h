/*
 * zunespots — where you are in each podcast episode and audiobook part on the Zune.
 *
 * The Zune keeps your place in its own database (ZMDB). Each podcast episode
 * (record type 0x10) and audiobook part (0x12) holds a playback position in ms
 * at offset 0x0C of its record (field interpretation credited to
 * XuneSyncLibrary's ZMDB parsers; podcast offset confirmed on hardware in
 * libzune's spoken-media research). Read-only: nothing is written to the Zune.
 * License: GPL-3.0-or-later (uses libzune's ZMDB transport).
 */
#ifndef ZUNESYNC_ZUNESPOTS_H
#define ZUNESYNC_ZUNESPOTS_H

#include <stdint.h>
#include <zune.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t item_id;   /* = the MTP object handle */
    uint32_t ms;        /* where you are */
    uint8_t kind;       /* 0x10 podcast episode, 0x12 audiobook part */
} ZuneSpot;

/* 0 = read (free *spots with free()), -1 = couldn't. Serialize with other device work. */
int zune_read_spots(ZuneDeviceHandle dev, ZuneSpot **spots, int *count);

#ifdef __cplusplus
}
#endif
#endif
