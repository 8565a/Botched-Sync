/* See zunespots.h. License: GPL-3.0-or-later */
#include "zunespots.h"
#include "zune_internal.h"

#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static int parse(const uint8_t *d, size_t n, ZuneSpot **spots, int *count)
{
    if (n < 0x30 || memcmp(d, "ZMDB", 4) || memcmp(d + 0x20, "ZMed", 4))
        return -1;
    size_t desc = 0x30;
    while (desc < 0x100 && desc + 4 <= n && memcmp(d + desc, "ZArr", 4)) desc += 4;
    if (desc >= 0x100 || desc + 20 > n || le16(d + desc + 6) != 8)
        return -1;
    uint32_t entries = le32(d + desc + 8);
    size_t index = le32(d + desc + 16);
    if (index > n || entries > (n - index) / 8 || entries > 1000000u)
        return -1;
    ZuneSpot *out = entries ? calloc(entries, sizeof *out) : NULL;
    if (entries && !out)
        return -1;
    int k = 0;
    for (uint32_t i = 0; i < entries; ++i) {
        const uint32_t id = le32(d + index + (size_t)i * 8);
        const uint32_t off = le32(d + index + (size_t)i * 8 + 4);
        const uint8_t kind = (uint8_t)(id >> 24);
        if (kind != 0x10 && kind != 0x12) continue;
        if (off < 4 || off > n) continue;
        const uint32_t size = le32(d + off - 4) & 0xffffffu;
        if (size < 0x10 || size > n - off) continue;
        out[k].item_id = id;
        out[k].ms = le32(d + off + 0x0C);
        out[k].kind = kind;
        ++k;
    }
    *spots = out;
    *count = k;
    return 0;
}

int zune_read_spots(ZuneDeviceHandle dev, ZuneSpot **spots, int *count)
{
    if (!spots || !count) return -1;
    *spots = NULL;
    *count = 0;
    if (!dev || !dev->mtpz_authenticated ||
        (dev->device_family != ZUNE_FAMILY_KEEL && dev->device_family != ZUNE_FAMILY_DRACO &&
         dev->device_family != ZUNE_FAMILY_PAVO))
        return -1;
    uint8_t *payload = NULL;
    uint32_t length = 0;
    if (zune_zmdb_read_payload(&dev->usb, &payload, &length) || !payload)
        return -1;
    const uint16_t want = dev->device_family == ZUNE_FAMILY_PAVO ? 5 : 2;
    int r = (length >= 0x26 && le16(payload + 0x24) == want) ? parse(payload, length, spots, count) : -1;
    free(payload);
    return r;
}
