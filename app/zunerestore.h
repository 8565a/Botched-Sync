/*
 * zunerestore — firmware restore for the Zune 30, the way the Zune software's
 * "restore" reinstalls the player's own software.
 *
 * The Zune takes a new firmware image over its normal USB (MTP) connection:
 * SendObjectInfo with object format 0xB802 (firmware staging), SendObject with
 * the nk.bin bytes, then vendor operation 0x9204, after which the Zune writes
 * the image to its system partition and restarts. The same channel is there
 * in the bootloader's USB recovery mode, so a Zune that won't start can be
 * restored too. Protocol as documented and verified on a Zune 30 by
 * github.com/Zunelzq/zune30-cjk (docs/17-wire-flash.md, MIT) and seen in
 * libzune's firmware-flash capture (WIRE_CAPTURE_FINDINGS.md).
 *
 * By default only nk.bin (the Zune's operating system) is sent, and the
 * bootloader stays untouched, so recovery mode stays available even if an
 * image doesn't start. recovery.bin and eboot.bin (the bootloader) can go
 * too; which combinations are safe is decided in firmwareplan.h.
 *
 * License: GPL-3.0-or-later (uses libzune's PTP layer).
 */
#ifndef ZUNESYNC_ZUNERESTORE_H
#define ZUNESYNC_ZUNERESTORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ZuneDevice;

#define ZR_FORMAT_FIRMWARE   0xB802u   /* firmware staging object */
#define ZR_OP_COMMIT         0x9204u   /* install the staged image and restart */
#define ZR_RECOVERY_VERSION  "00.00.00000.00-00.00"   /* Zune 30; others end in -00000 */
#define ZR_MIN_IMAGE_BYTES   1000000u    /* nk.bin */
#define ZR_MAX_IMAGE_BYTES   32000000u
#define ZR_MAX_FILES         3

/* ---- firmware image check (no device needed) ---- */

typedef struct {
    uint32_t file_size;
    uint32_t image_start;      /* B000FF header: where the image loads */
    uint32_t image_length;
    uint32_t blocks;           /* data records */
    uint32_t entry;            /* the end record's checksum field (entry point) */
} ZrImageInfo;

/* Checks that path is a whole, undamaged Windows CE "B000FF" image of a
 * plausible size: signature, every record inside the image's range, every
 * record's checksum, the end record present and nothing after it.
 * Returns 0 when it is fine; otherwise -1 with a plain-English reason in err. */
int zr_check_image(const char *path, ZrImageInfo *info, char *err, size_t errlen);

/* Same, on bytes already in memory. */
int zr_check_image_bytes(const uint8_t *data, size_t len, ZrImageInfo *info,
                         char *err, size_t errlen);

/* ---- device state ---- */

typedef struct {
    char version[64];          /* DeviceInfo DeviceVersion, e.g. 03.30.00039.00-00435 */
    char model[64];
    int  recovery;             /* 1: bootloader USB recovery mode (version 00.00.00000.00-...) */
    int  can_stage;            /* advertises format 0xB802 */
    int  can_commit;           /* advertises SendObjectInfo, SendObject and 0x9204 */
} ZrDeviceState;

/* Reads the Zune's DeviceInfo. Works without MTPZ sign-in, so it also works in
 * recovery mode. Returns 0 on success, -1 if the Zune didn't answer. */
int zr_read_state(struct ZuneDevice *dev, ZrDeviceState *state);

/* ---- the restore ---- */

enum {
    ZR_OK = 0,              /* image sent and committed: the Zune is restarting */
    ZR_BAD_IMAGE = -1,
    ZR_NO_DEVICE = -2,
    ZR_NOT_SUPPORTED = -3,  /* this Zune doesn't offer the firmware channel */
    ZR_QUEUE_BUSY = -4,     /* something is already staged; nothing was sent */
    ZR_STAGE_REFUSED = -5,  /* SendObjectInfo refused; nothing was sent */
    ZR_SEND_FAILED = -6,    /* transfer broke off; not committed, nothing installed */
};

typedef void (*ZrStageFn)(const char *stage, void *ctx);

/* One file to install. name is what the Zune files it as and must be
 * "eboot.bin", "nk.bin" or "recovery.bin" (the Zune routes them by name).
 * verified: the caller already matched it to the firmware list's size and
 * SHA-256, so only its size is checked here; otherwise it must pass
 * zr_check_image. */
typedef struct {
    const char *name;
    const char *path;
    int verified;
} ZrFile;

/* Checks the image, stages it, sends it and commits it. Stops before sending
 * anything if a check fails. After ZR_OK the USB connection is gone (the Zune
 * restarts): the caller must zune_sever() the handle with zr_forget() first
 * and reconnect with zune_breach() once the Zune is back. */
int zr_flash(struct ZuneDevice *dev, const char *nk_path, ZrStageFn stage, void *ctx,
             char *err, size_t errlen);

/* The same for several files, staged in the order given (the Zune 30's
 * order is eboot.bin, nk.bin, recovery.bin) and committed together. Every
 * file is checked before anything is sent; if one fails to send, nothing is
 * committed. */
int zr_flash_set(struct ZuneDevice *dev, const ZrFile *files, int count, ZrStageFn stage, void *ctx,
                 char *err, size_t errlen);

/* Marks the handle's session as gone so zune_sever() doesn't wait on a
 * CloseSession the restarting Zune will never answer. */
void zr_forget(struct ZuneDevice *dev);

#ifdef __cplusplus
}
#endif

#endif
