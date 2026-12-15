/*
 * Test for app/zunerestore.c against a fake Zune (zunerestore_fake.c): image
 * checks, DeviceInfo parsing, and the restore sequence. No Zune needed.
 *
 *   gcc -std=c99 -D_GNU_SOURCE -I../libzune/include -I../libzune/src -Iapp \
 *       tools/zunerestore_test.c tools/zunerestore_fake.c app/zunerestore.c -o /tmp/zr && (cd /tmp && ./zr)
 *
 * License: GPL-3.0-or-later
 */
#include "zunerestore.h"
#include "zune_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int fake_recovery, fake_queue, fake_has_fw, fake_refuse_stage, fake_refuse_at, fake_stage_count; extern char fake_log[]; extern size_t fake_sent, fake_oilen; extern uint8_t fake_oi[];
static int fails = 0;
#define CHECK(c, m) do { if (c) printf("ok   %s\n", m); else { printf("FAIL %s\n", m); fails++; } } while (0)

static uint8_t *make_image(size_t *len, int mode) {
    /* 3 records of ~600 KB each at 0x88200000 */
    size_t cap = 4u<<20; uint8_t *b = calloc(1, cap), *p = b;
    memcpy(p, "B000FF\n", 7); p += 7;
    uint32_t start = 0x88200000, rec = 600000, nrec = 3;
    #define W32(v) do{ uint32_t _v=(v); memcpy(p,&_v,4); p+=4; }while(0)
    W32(start); W32(rec*nrec);
    for (uint32_t r = 0; r < nrec; r++) {
        W32(start + r*rec); W32(rec);
        uint8_t *sumat = p; p += 4; uint32_t sum = 0;
        for (uint32_t i = 0; i < rec; i++) { p[i] = (uint8_t)(i*7 + r); sum += p[i]; }
        memcpy(sumat, &sum, 4); p += rec;
    }
    W32(0); W32(0x88201000); W32(0);   /* end record as Microsoft writes it: entry point in the length */
    *len = p - b;
    if (mode == 1) b[5000] ^= 0xFF;           /* corrupt data */
    if (mode == 2) *len -= 12;                /* missing end record */
    if (mode == 3) *len -= 100000;            /* truncated */
    if (mode == 4) memcpy(b, "B000FX\n", 7);  /* bad signature */
    return b;
}
static const char *write_img(const char *path, int mode) {
    size_t n; uint8_t *b = make_image(&n, mode); FILE *f = fopen(path, "wb"); fwrite(b,1,n,f); fclose(f); free(b); return path;
}
static void st(const char *s, void *c){ (void)c; printf("     stage: %s\n", s); }

int main(void) {
    char err[256]; ZrImageInfo info;
    CHECK(zr_check_image(write_img("good.bin",0), &info, err, sizeof err) == 0, "good image passes");
    CHECK(info.blocks == 3 && info.image_start == 0x88200000 && info.entry == 0x88201000, "header, records and entry read");
    const char *names[] = {"", "corrupted data", "missing end record", "truncated file", "bad signature"};
    for (int m = 1; m <= 4; m++) {
        char lbl[80]; err[0]=0;
        int r = zr_check_image(write_img("bad.bin", m), NULL, err, sizeof err);
        snprintf(lbl, sizeof lbl, "rejects %s", names[m]); CHECK(r != 0 && err[0], lbl); printf("     -> %s\n", err);
    }
    { FILE *f=fopen("small.bin","wb"); fwrite("B000FF\n",1,7,f); fwrite(err,1,100,f); fclose(f);
      CHECK(zr_check_image("small.bin", NULL, err, sizeof err) != 0, "rejects too-small file"); }

    struct ZuneDevice dev; memset(&dev, 0, sizeof dev); dev.storage_id = 0x10001;
    ZrDeviceState s;
    CHECK(zr_read_state(&dev, &s) == 0 && !s.recovery && s.can_stage && s.can_commit, "normal mode: channel found");
    printf("     version %s model %s\n", s.version, s.model);
    fake_recovery = 1;
    CHECK(zr_read_state(&dev, &s) == 0 && s.recovery, "recovery mode detected");
    fake_recovery = 0; fake_has_fw = 0;
    CHECK(zr_read_state(&dev, &s) == 0 && !s.can_stage && !s.can_commit, "no channel detected");
    fake_log[0]=0;
    CHECK(zr_flash(&dev, "good.bin", NULL, NULL, err, sizeof err) == ZR_NOT_SUPPORTED, "refuses when channel missing");
    CHECK(strstr(fake_log, "100C") == NULL, "  ...and sent nothing");
    fake_has_fw = 1;

    fake_log[0]=0;
    CHECK(zr_flash(&dev, "bad.bin", NULL, NULL, err, sizeof err) == ZR_BAD_IMAGE && fake_log[0]==0, "bad image: stops before talking to the zune");

    fake_queue = 1; fake_log[0]=0;
    CHECK(zr_flash(&dev, "good.bin", NULL, NULL, err, sizeof err) == ZR_QUEUE_BUSY && !strstr(fake_log,"100C"), "busy queue: stops before staging");
    fake_queue = 0;

    fake_refuse_stage = 1; fake_log[0]=0;
    CHECK(zr_flash(&dev, "good.bin", NULL, NULL, err, sizeof err) == ZR_STAGE_REFUSED && !strstr(fake_log,"100D"), "refused staging: never sends or commits");
    fake_refuse_stage = 0;

    fake_log[0]=0; fake_sent = 0;
    int r = zr_flash(&dev, "good.bin", st, NULL, err, sizeof err);
    CHECK(r == ZR_OK, "full restore returns ok even though the zune drops off");
    printf("     ops: %s\n", fake_log);
    CHECK(strstr(fake_log, "1001 1007 100C 100D 9204") != NULL, "order: info, queue, stage, send, commit");
    size_t n; uint8_t *b = make_image(&n, 0); free(b);
    CHECK(fake_sent == n, "every byte of nk.bin sent");
    uint32_t sz; memcpy(&sz, fake_oi + 8, 4); uint16_t fmt; memcpy(&fmt, fake_oi + 4, 2);
    CHECK(fmt == 0xB802 && sz == n, "ObjectInfo: format 0xB802 and the right size");
    CHECK(fake_oi[52] == 7 && fake_oi[53] == 'n' && fake_oi[55] == 'k', "ObjectInfo: file name nk.bin");
    CHECK(fake_oilen == 53 + 7*2 + 3, "ObjectInfo: same length as the verified tool's");
    /* three files: eboot, nk, recovery, committed once */
    { FILE *f = fopen("eboot.bin","wb"); uint8_t b[300000]; memset(b,1,sizeof b); memcpy(b,"B000FF\n",7); fwrite(b,1,sizeof b,f); fclose(f);
      f = fopen("recovery.bin","wb"); uint8_t c[400000]; memset(c,2,sizeof c); memcpy(c,"B000FF\n",7); fwrite(c,1,sizeof c,f); fclose(f); }
    ZrFile set[3] = { {"eboot.bin","eboot.bin",1}, {"nk.bin","good.bin",1}, {"recovery.bin","recovery.bin",0} };
    fake_log[0]=0;
    CHECK(zr_flash_set(&dev, set, 3, NULL, NULL, err, sizeof err) == ZR_OK, "three-file set installs");
    printf("     ops: %s\n", fake_log);
    CHECK(strstr(fake_log, "100C 100D 100C 100D 100C 100D 9204") != NULL, "  ...each staged and sent, one commit");
    fake_log[0]=0; fake_stage_count=0; fake_refuse_at=2;
    CHECK(zr_flash_set(&dev, set, 3, NULL, NULL, err, sizeof err) == ZR_STAGE_REFUSED && !strstr(fake_log,"9204"), "refusal on the 2nd file: no commit");
    printf("     -> %s\n", err);
    fake_refuse_at=0;
    ZrFile dup[2] = { {"nk.bin","good.bin",0}, {"nk.bin","good.bin",0} }; fake_log[0]=0;
    CHECK(zr_flash_set(&dev, dup, 2, NULL, NULL, err, sizeof err) == ZR_BAD_IMAGE && fake_log[0]==0, "same file twice refused before talking to the zune");
    ZrFile badname[1] = { {"xldr.bin","good.bin",0} };
    CHECK(zr_flash_set(&dev, badname, 1, NULL, NULL, err, sizeof err) == ZR_BAD_IMAGE, "unknown file name refused");
    zr_forget(&dev); CHECK(dev.hd_transport_uncertain == 1, "forget skips CloseSession");
    printf("%s\n", fails ? "SOME TESTS FAILED" : "all tests passed");
    return fails != 0;
}
