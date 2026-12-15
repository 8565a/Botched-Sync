/*
 * zunerestore — firmware restore for the Zune 30. See zunerestore.h.
 * License: GPL-3.0-or-later
 */
#include "zunerestore.h"

#include "zune_internal.h"   /* struct ZuneDevice: its PTP session */
#include "ptp.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef O_BINARY
#define O_BINARY 0
#endif

#define OP_GET_OBJECT_HANDLES  0x1007u
#define OP_SEND_OBJECT_INFO    0x100Cu
#define OP_SEND_OBJECT         0x100Du
#define DEFAULT_STORAGE        0x00010001u

static void say(char *err, size_t errlen, const char *fmt, ...)
{
    if (!err || errlen == 0)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- image check ----
 *
 * Windows CE .bin ("B000FF") layout:
 *   "B000FF\n"  ImageStart(u32)  ImageLength(u32)
 *   records:    Address(u32) Length(u32) Checksum(u32) data[Length]
 *   end record: Address 0, Length = entry point, Checksum 0 (as in Microsoft's
 *               Zune images; some write-ups swap the last two, also accepted)
 * A record's checksum is the 32-bit sum of its data bytes. (Some write-ups say
 * CRC-32; an image passes if every record matches one rule or the other.) */

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    static uint32_t table[256];
    static int ready = 0;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = 1;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

int zr_check_image_bytes(const uint8_t *data, size_t len, ZrImageInfo *info,
                         char *err, size_t errlen)
{
    ZrImageInfo local;
    if (!info)
        info = &local;
    memset(info, 0, sizeof(*info));
    info->file_size = (uint32_t)len;

    if (len < 15 || memcmp(data, "B000FF\n", 7) != 0) {
        say(err, errlen, "This isn't a Zune firmware image (it doesn't start with the B000FF signature).");
        return -1;
    }
    if (len < ZR_MIN_IMAGE_BYTES || len > ZR_MAX_IMAGE_BYTES) {
        say(err, errlen, "The image is %zu bytes; a Zune system image is between 1 and 32 MB.", len);
        return -1;
    }
    info->image_start = le32(data + 7);
    info->image_length = le32(data + 11);
    const uint64_t lo = info->image_start;
    const uint64_t hi = lo + info->image_length;
    if (info->image_length == 0) {
        say(err, errlen, "The image header says it's empty.");
        return -1;
    }

    size_t pos = 15;
    int sum_ok = 1, crc_ok = 1, ended = 0;
    while (pos + 12 <= len) {
        const uint32_t addr = le32(data + pos);
        const uint32_t size = le32(data + pos + 4);
        const uint32_t check = le32(data + pos + 8);
        pos += 12;
        if (addr == 0) {
            /* End record. Microsoft's images put the entry point in the length
             * field (checksum 0); some write-ups put it in the checksum. */
            info->entry = size ? size : check;
            ended = 1;
            break;
        }
        if (size > len - pos) {
            say(err, errlen, "The image is cut short: record %u runs past the end of the file. "
                "The download or copy is probably incomplete.", info->blocks + 1);
            return -1;
        }
        if ((uint64_t)addr < lo || (uint64_t)addr + size > hi) {
            say(err, errlen, "Record %u lies outside the image's own address range, so the file is damaged.",
                info->blocks + 1);
            return -1;
        }
        uint32_t sum = 0;
        for (uint32_t i = 0; i < size; i++)
            sum += data[pos + i];
        if (sum != check)
            sum_ok = 0;
        if (crc_ok && crc32_of(data + pos, size) != check)
            crc_ok = 0;
        if (!sum_ok && !crc_ok) {
            say(err, errlen, "Record %u fails its checksum, so the file is damaged.", info->blocks + 1);
            return -1;
        }
        pos += size;
        info->blocks++;
    }
    if (!ended) {
        say(err, errlen, "The image has no end record. The download or copy is probably incomplete.");
        return -1;
    }
    if (info->blocks == 0) {
        say(err, errlen, "The image has no data in it.");
        return -1;
    }
    if (pos != len) {
        say(err, errlen, "There are %zu extra bytes after the image's end record.", len - pos);
        return -1;
    }
    return 0;
}

int zr_check_image(const char *path, ZrImageInfo *info, char *err, size_t errlen)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        say(err, errlen, "Couldn't open the firmware file: %s", strerror(errno));
        return -1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        say(err, errlen, "Couldn't read the firmware file.");
        return -1;
    }
    const long n = ftell(f);
    if (n < 0 || (unsigned long)n > ZR_MAX_IMAGE_BYTES + 1u) {
        fclose(f);
        say(err, errlen, "The file is too big to be a Zune system image.");
        return -1;
    }
    rewind(f);
    uint8_t *buf = malloc(n > 0 ? (size_t)n : 1);
    if (!buf) {
        fclose(f);
        say(err, errlen, "Out of memory.");
        return -1;
    }
    const size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) {
        free(buf);
        say(err, errlen, "Couldn't read the whole firmware file.");
        return -1;
    }
    const int r = zr_check_image_bytes(buf, got, info, err, errlen);
    free(buf);
    return r;
}

/* ---- DeviceInfo ---- */

typedef struct {
    const uint8_t *p;
    size_t n, at;
    int bad;
} Rd;

static uint16_t rd16(Rd *r)
{
    if (r->at + 2 > r->n) { r->bad = 1; return 0; }
    uint16_t v = (uint16_t)(r->p[r->at] | (r->p[r->at + 1] << 8));
    r->at += 2;
    return v;
}

static uint32_t rd32(Rd *r)
{
    if (r->at + 4 > r->n) { r->bad = 1; return 0; }
    uint32_t v = le32(r->p + r->at);
    r->at += 4;
    return v;
}

/* PTP string: count of UTF-16 units (with the terminator), then the units.
 * Kept as ASCII: DeviceVersion and Model are plain ASCII on every Zune. */
static void rdstr(Rd *r, char *out, size_t outlen)
{
    if (outlen) out[0] = 0;
    if (r->at + 1 > r->n) { r->bad = 1; return; }
    const unsigned units = r->p[r->at++];
    size_t o = 0;
    for (unsigned i = 0; i < units; i++) {
        uint16_t c = rd16(r);
        if (r->bad) return;
        if (c == 0) continue;
        if (o + 1 < outlen)
            out[o++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }
    if (outlen) out[o < outlen ? o : outlen - 1] = 0;
}

/* u16 array; returns 1 if any of want[] (count nwant) is in it, all recorded in found[] */
static void rdarr(Rd *r, const uint16_t *want, int nwant, int *found)
{
    const uint32_t count = rd32(r);
    if (r->bad || count > 4096) { r->bad = 1; return; }
    for (uint32_t i = 0; i < count; i++) {
        const uint16_t v = rd16(r);
        if (r->bad) return;
        for (int k = 0; k < nwant; k++)
            if (v == want[k]) found[k] = 1;
    }
}

int zr_read_state(struct ZuneDevice *dev, ZrDeviceState *st)
{
    memset(st, 0, sizeof(*st));
    if (!dev)
        return -1;
    uint8_t *info = NULL;
    uint32_t len = 0;
    uint16_t resp = 0;
    if (ptp_transaction(&dev->ptp, PTP_OC_GetDeviceInfo, NULL, 0, PTP_DP_GETDATA,
                        NULL, 0, &info, &len, &resp, NULL, NULL) != 0 || !info) {
        free(info);
        return -1;
    }

    Rd r = { info, len, 0, 0 };
    char skip[256];
    rd16(&r);                 /* StandardVersion */
    rd32(&r);                 /* VendorExtensionID */
    rd16(&r);                 /* VendorExtensionVersion */
    rdstr(&r, skip, sizeof(skip));
    rd16(&r);                 /* FunctionalMode */
    const uint16_t ops[] = { OP_SEND_OBJECT_INFO, OP_SEND_OBJECT, ZR_OP_COMMIT };
    int have_ops[3] = { 0, 0, 0 };
    rdarr(&r, ops, 3, have_ops);           /* OperationsSupported */
    rdarr(&r, NULL, 0, NULL);              /* EventsSupported */
    rdarr(&r, NULL, 0, NULL);              /* DevicePropertiesSupported */
    const uint16_t fw[] = { ZR_FORMAT_FIRMWARE };
    int have_fw[2] = { 0, 0 };
    rdarr(&r, fw, 1, have_fw);             /* CaptureFormats */
    rdarr(&r, fw, 1, have_fw + 1);         /* PlaybackFormats */
    rdstr(&r, skip, sizeof(skip));         /* Manufacturer */
    rdstr(&r, st->model, sizeof(st->model));
    rdstr(&r, st->version, sizeof(st->version));
    free(info);
    if (r.bad && !st->version[0])
        return -1;

    st->can_stage = have_fw[0] || have_fw[1];
    st->can_commit = have_ops[0] && have_ops[1] && have_ops[2];
    /* Zune 30: 00.00.00000.00-00.00; Zune 4/8/16 and 80/120: 00.00.00000.00-00000 */
    st->recovery = strncmp(st->version, "00.00.00000.00-", 15) == 0;
    return 0;
}

/* ---- the restore ---- */

static void put16(uint8_t **p, uint16_t v) { (*p)[0] = (uint8_t)v; (*p)[1] = (uint8_t)(v >> 8); *p += 2; }
static void put32(uint8_t **p, uint32_t v) { for (int i = 0; i < 4; i++) (*p)[i] = (uint8_t)(v >> (8 * i)); *p += 4; }
static void putstr(uint8_t **p, const char *s)
{
    const size_t n = strlen(s);
    if (n == 0) { *(*p)++ = 0; return; }
    *(*p)++ = (uint8_t)(n + 1);
    for (size_t i = 0; i < n; i++) put16(p, (uint8_t)s[i]);
    put16(p, 0);
}

/* Standard ObjectInfo dataset (PIMA 15740 5.5.2), exactly as the verified
 * flashing tool sends it. Returns its length. */
static size_t object_info(uint8_t *buf, const char *name, uint32_t size)
{
    uint8_t *p = buf;
    put32(&p, 0xFFFFFFFFu);          /* StorageID */
    put16(&p, ZR_FORMAT_FIRMWARE);   /* ObjectFormat */
    put16(&p, 0);                    /* ProtectionStatus */
    put32(&p, size);                 /* ObjectCompressedSize */
    put16(&p, 0);                    /* ThumbFormat */
    put32(&p, 0);                    /* ThumbCompressedSize */
    put32(&p, 0); put32(&p, 0);      /* ThumbPixWidth / Height */
    put32(&p, 0); put32(&p, 0); put32(&p, 0);  /* ImagePixWidth / Height / BitDepth */
    put32(&p, 0);                    /* ParentObject */
    put16(&p, 0);                    /* AssociationType */
    put32(&p, 0);                    /* AssociationDesc */
    put32(&p, 0);                    /* SequenceNumber */
    putstr(&p, name);                /* Filename */
    putstr(&p, "");                  /* CaptureDate */
    putstr(&p, "");                  /* ModificationDate */
    putstr(&p, "");                  /* Keywords */
    return (size_t)(p - buf);
}

static void stage_cb(ZrStageFn fn, void *ctx, const char *text)
{
    if (fn) fn(text, ctx);
}

/* Size limits per file, generous around the catalog's sizes. */
static int file_limits(const char *name, uint32_t *lo, uint32_t *hi)
{
    if (strcmp(name, "nk.bin") == 0) { *lo = ZR_MIN_IMAGE_BYTES; *hi = ZR_MAX_IMAGE_BYTES; return 0; }
    if (strcmp(name, "recovery.bin") == 0) { *lo = 200000u; *hi = 8000000u; return 0; }
    if (strcmp(name, "eboot.bin") == 0) { *lo = 50000u; *hi = 2000000u; return 0; }
    return -1;
}

static long file_size(const char *path)
{
    struct stat sb;
    if (stat(path, &sb) != 0 || !S_ISREG(sb.st_mode))
        return -1;
    return (long)sb.st_size;
}

int zr_flash_set(struct ZuneDevice *dev, const ZrFile *files, int count, ZrStageFn stage, void *ctx,
                 char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    if (!dev) {
        say(err, errlen, "The Zune isn't connected.");
        return ZR_NO_DEVICE;
    }
    if (count < 1 || count > ZR_MAX_FILES) {
        say(err, errlen, "Nothing to install.");
        return ZR_BAD_IMAGE;
    }

    /* 1. Every file, before anything is sent. */
    stage_cb(stage, ctx, "checking the firmware files");
    uint32_t sizes[ZR_MAX_FILES];
    for (int i = 0; i < count; i++) {
        uint32_t lo, hi;
        if (!files[i].name || !files[i].path || file_limits(files[i].name, &lo, &hi) != 0) {
            say(err, errlen, "Unknown firmware file name.");
            return ZR_BAD_IMAGE;
        }
        for (int j = 0; j < i; j++)
            if (strcmp(files[i].name, files[j].name) == 0) {
                say(err, errlen, "%s is in the set twice.", files[i].name);
                return ZR_BAD_IMAGE;
            }
        const long n = file_size(files[i].path);
        if (n < 0) {
            say(err, errlen, "Couldn't open %s.", files[i].name);
            return ZR_BAD_IMAGE;
        }
        if ((unsigned long)n < lo || (unsigned long)n > hi) {
            say(err, errlen, "%s is %ld bytes, which isn't a plausible size for it.", files[i].name, n);
            return ZR_BAD_IMAGE;
        }
        if (!files[i].verified) {
            char why[200];
            ZrImageInfo img;
            if (zr_check_image(files[i].path, &img, why, sizeof(why)) != 0 && strcmp(files[i].name, "nk.bin") == 0) {
                say(err, errlen, "%s: %s", files[i].name, why);
                return ZR_BAD_IMAGE;
            }
            if (strcmp(files[i].name, "nk.bin") != 0) {
                /* recovery.bin from your own file: at least the B000FF signature. */
                FILE *f = fopen(files[i].path, "rb");
                char sig[7] = { 0 };
                const int okSig = f && fread(sig, 1, 7, f) == 7 && memcmp(sig, "B000FF\n", 7) == 0;
                if (f) fclose(f);
                if (!okSig) {
                    say(err, errlen, "%s isn't a Zune firmware image.", files[i].name);
                    return ZR_BAD_IMAGE;
                }
            }
        }
        sizes[i] = (uint32_t)n;
    }

    /* 2. The Zune offers the firmware channel. */
    ZrDeviceState st;
    if (zr_read_state(dev, &st) != 0) {
        say(err, errlen, "The Zune didn't answer.");
        return ZR_NO_DEVICE;
    }
    if (!st.can_stage || !st.can_commit) {
        say(err, errlen, "This Zune (firmware %s) doesn't offer firmware installs over USB.",
            st.version[0] ? st.version : "unknown");
        return ZR_NOT_SUPPORTED;
    }
    const uint32_t storage = dev->storage_id ? dev->storage_id : DEFAULT_STORAGE;

    /* 3. Nothing staged earlier and still waiting: it would be installed too. */
    {
        uint32_t params[3] = { storage, ZR_FORMAT_FIRMWARE, 0 };
        uint8_t *data = NULL;
        uint32_t dlen = 0;
        uint16_t resp = 0;
        if (ptp_transaction(&dev->ptp, OP_GET_OBJECT_HANDLES, params, 3, PTP_DP_GETDATA,
                            NULL, 0, &data, &dlen, &resp, NULL, NULL) == 0 && data && dlen >= 4) {
            const uint32_t queued = le32(data);
            free(data);
            if (queued != 0) {
                say(err, errlen, "The Zune still has firmware waiting from an earlier try, and it would be "
                    "installed along with this. Nothing was sent. Unplug the Zune, restart it (hold Back and "
                    "Up), and try again.");
                return ZR_QUEUE_BUSY;
            }
        } else {
            free(data);   /* not answered: carry on, as the Zune software does */
        }
    }

    /* 4. Stage and send each file. */
    for (int i = 0; i < count; i++) {
        char text[96];
        snprintf(text, sizeof(text), "sending %s to your zune (%d of %d)", files[i].name, i + 1, count);
        stage_cb(stage, ctx, text);
        uint8_t oi[256];
        const size_t oilen = object_info(oi, files[i].name, sizes[i]);
        uint32_t sparams[2] = { storage, 0xFFFFFFFFu };
        uint32_t rparams[PTP_MAX_PARAMS] = { 0 };
        int nr = 0;
        uint16_t resp = 0;
        if (ptp_transaction(&dev->ptp, OP_SEND_OBJECT_INFO, sparams, 2, PTP_DP_SENDDATA,
                            oi, oilen, NULL, NULL, &resp, rparams, &nr) != 0 || nr < 3) {
            say(err, errlen, "The Zune refused %s (response 0x%04X). Nothing was installed.%s",
                files[i].name, (unsigned)dev->ptp.last_response,
                i > 0 ? " Restart the Zune (hold Back and Up) before trying again: files sent before it are "
                        "still waiting on it." : "");
            return ZR_STAGE_REFUSED;
        }
        const int fd = open(files[i].path, O_RDONLY | O_BINARY);
        if (fd < 0) {
            say(err, errlen, "Couldn't open %s: %s. Nothing was installed; restart the Zune before trying again.",
                files[i].name, strerror(errno));
            return ZR_SEND_FAILED;
        }
        resp = 0;
        const int sent = ptp_transaction_file(&dev->ptp, OP_SEND_OBJECT, NULL, 0, fd, sizes[i], &resp);
        close(fd);
        if (sent != 0) {
            say(err, errlen, "Sending %s broke off (response 0x%04X). Nothing was installed, so the Zune still "
                "has its old software. Restart it (hold Back and Up) and try again.",
                files[i].name, (unsigned)resp);
            return ZR_SEND_FAILED;
        }
    }

    /* 5. Commit. The Zune installs and restarts, so the answer usually never
     * comes: the USB connection drops. That is expected. */
    stage_cb(stage, ctx, "installing (your zune restarts)");
    ptp_transaction(&dev->ptp, ZR_OP_COMMIT, NULL, 0, PTP_DP_NODATA,
                    NULL, 0, NULL, NULL, NULL, NULL, NULL);
    return ZR_OK;
}

int zr_flash(struct ZuneDevice *dev, const char *nk_path, ZrStageFn stage, void *ctx,
             char *err, size_t errlen)
{
    const ZrFile f = { "nk.bin", nk_path, 0 };
    return zr_flash_set(dev, &f, 1, stage, ctx, err, errlen);
}

void zr_forget(struct ZuneDevice *dev)
{
    if (dev)
        dev->hd_transport_uncertain = 1;
}
