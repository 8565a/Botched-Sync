/* Botched Sync — erase a Zune back to empty (see zunereset.h).
 * License: GPL-3.0-or-later */
#include "zunereset.h"

#include "zune_internal.h"   /* struct ZuneDevice: its PTP session */
#include "ptp.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OC_FORMAT_STORE  0x100Fu
#define OC_DELETE_OBJECT 0x100Bu
#define OC_STORAGE_IDS   0x1004u

static void say(char *err, size_t errlen, const char *fmt, ...)
{
    if (!err || !errlen) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Which operations the Zune offers: DeviceInfo's OperationsSupported list. */
static int offers(struct ZuneDevice *dev, int *format, int *del)
{
    uint8_t *d = NULL;
    uint32_t n = 0, at = 0;
    uint16_t resp = 0;
    *format = *del = 0;
    if (ptp_transaction(&dev->ptp, PTP_OC_GetDeviceInfo, NULL, 0, PTP_DP_GETDATA,
                        NULL, 0, &d, &n, &resp, NULL, NULL) != 0 || !d)
        { free(d); return -1; }
    at = 2 + 4 + 2;                       /* StandardVersion, VendorExtensionID, VendorExtensionVersion */
    if (at < n) at += 1 + 2u * d[at];     /* VendorExtensionDesc (PTP string) */
    at += 2;                              /* FunctionalMode */
    if (at + 4 > n) { free(d); return -1; }
    const uint32_t count = le32(d + at);
    at += 4;
    for (uint32_t i = 0; i < count && at + 2 <= n; i++, at += 2) {
        const uint16_t op = (uint16_t)(d[at] | d[at + 1] << 8);
        if (op == OC_FORMAT_STORE) *format = 1;
        if (op == OC_DELETE_OBJECT) *del = 1;
    }
    free(d);
    return 0;
}

int zreset_erase(struct ZuneDevice *dev, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    if (!dev) { say(err, errlen, "The Zune isn't connected."); return ZRESET_FAILED; }
    int canFormat = 0, canDelete = 0;
    if (offers(dev, &canFormat, &canDelete) != 0) {
        say(err, errlen, "The Zune didn't answer. Unplug it, plug it back in and try again.");
        return ZRESET_FAILED;
    }

    if (canFormat) {
        uint8_t *ids = NULL;
        uint32_t n = 0;
        uint16_t resp = 0;
        if (ptp_transaction(&dev->ptp, OC_STORAGE_IDS, NULL, 0, PTP_DP_GETDATA,
                            NULL, 0, &ids, &n, &resp, NULL, NULL) == 0 && ids && n >= 4) {
            const uint32_t count = le32(ids);
            int formatted = 0, failed = 0;
            for (uint32_t i = 0; i < count && 4 + 4 * (i + 1) <= n; i++) {
                uint32_t params[2] = { le32(ids + 4 + 4 * i), 0 };
                resp = 0;
                if (ptp_transaction(&dev->ptp, OC_FORMAT_STORE, params, 2, PTP_DP_NODATA,
                                    NULL, 0, NULL, NULL, &resp, NULL, NULL) == 0)
                    formatted++;
                else
                    failed++;
            }
            free(ids);
            if (formatted > 0 && failed == 0)
                return ZRESET_FORMATTED;
            if (!canDelete) {
                say(err, errlen, "The Zune refused to erase its storage (response 0x%04X).", resp);
                return ZRESET_FAILED;
            }
        } else {
            free(ids);
        }
    }

    if (canDelete) {
        uint32_t params[2] = { 0xFFFFFFFFu, 0 };   /* every object, any format */
        uint16_t resp = 0;
        if (ptp_transaction(&dev->ptp, OC_DELETE_OBJECT, params, 2, PTP_DP_NODATA,
                            NULL, 0, NULL, NULL, &resp, NULL, NULL) == 0)
            return ZRESET_DELETED_ALL;
        say(err, errlen, "The Zune refused to delete everything (response 0x%04X). Some things may be gone already.", resp);
        return ZRESET_FAILED;
    }
    say(err, errlen, "This Zune doesn't offer a way to erase itself over USB.");
    return ZRESET_NOT_OFFERED;
}
