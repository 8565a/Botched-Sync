/* Fake Zune for tools/zunerestore_test.c: the two PTP calls zunerestore uses.
 * License: GPL-3.0-or-later */
#include "zune_internal.h"
#include "ptp.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int fake_recovery = 0, fake_queue = 0, fake_has_fw = 1, fake_refuse_stage = 0, fake_refuse_at = 0, fake_stage_count = 0;
char fake_log[4096]; size_t fake_sent = 0; uint8_t fake_oi[512]; size_t fake_oilen = 0;
static void lg(const char *s){ strcat(fake_log, s); strcat(fake_log, " "); }

static void p16(uint8_t **p, uint16_t v){ (*p)[0]=v; (*p)[1]=v>>8; *p+=2; }
static void p32(uint8_t **p, uint32_t v){ for(int i=0;i<4;i++)(*p)[i]=v>>(8*i); *p+=4; }
static void ps(uint8_t **p, const char *s){ size_t n=strlen(s); if(!n){*(*p)++=0;return;} *(*p)++=n+1; for(size_t i=0;i<n;i++)p16(p,s[i]); p16(p,0);}
static void parr(uint8_t **p, const uint16_t *v, int n){ p32(p,n); for(int i=0;i<n;i++)p16(p,v[i]); }

int ptp_transaction(ptp_session_t *s, uint16_t op, uint32_t *params, int np, uint16_t flags,
    uint8_t *sd, uint64_t sl, uint8_t **rd, uint32_t *rl, uint16_t *rc, uint32_t *rp, int *rn)
{
    char b[64]; snprintf(b,sizeof b,"%04X", op); lg(b);
    s->last_response = 0x2001;
    if (op == 0x1001) {
        uint8_t *buf = calloc(1,1024), *p = buf;
        p16(&p,100); p32(&p,6); p16(&p,100); ps(&p,"microsoft.com: 1.0"); p16(&p,0);
        uint16_t ops[] = {0x1001,0x1002,0x1007,0x100C,0x100D,0x9204};
        parr(&p, ops, fake_has_fw ? 6 : 3);
        parr(&p, NULL, 0); parr(&p, NULL, 0); parr(&p, NULL, 0);
        uint16_t fmts[] = {0x3009, 0xB802, 0xB902};
        parr(&p, fmts, fake_has_fw ? 3 : 1);
        ps(&p,"Microsoft"); ps(&p,"Zune");
        ps(&p, fake_recovery ? "00.00.00000.00-00.00" : "03.30.00039.00-00435");
        ps(&p,"SER123");
        *rd = buf; *rl = p - buf; if (rc) *rc = 0x2001; return 0;
    }
    if (op == 0x1007) {
        if (np != 3 || params[1] != 0xB802) return -1;
        uint8_t *buf = calloc(1,16), *p = buf; p32(&p, fake_queue); if (fake_queue) p32(&p, 0x0ff00000);
        *rd = buf; *rl = p - buf; return 0;
    }
    if (op == 0x100C) {
        if (flags != PTP_DP_SENDDATA || np != 2) return -1;
        memcpy(fake_oi, sd, sl); fake_oilen = sl;
        fake_stage_count++;
        if (fake_refuse_stage || (fake_refuse_at && fake_stage_count == fake_refuse_at)) { s->last_response = 0x2002; return -1; }
        rp[0]=params[0]; rp[1]=0; rp[2]=0x0ff00000; *rn=3; return 0;
    }
    if (op == 0x9204) { s->last_response = 0; return -1; } /* device drops off */
    (void)rc; return -1;
}
int ptp_transaction_file(ptp_session_t *s, uint16_t op, uint32_t *params, int np, int fd, uint64_t len, uint16_t *rc)
{
    (void)s;(void)params;(void)np; char b[64]; snprintf(b,sizeof b,"%04X", op); lg(b);
    char buf[65536]; ssize_t n; size_t tot = 0;
    while ((n = read(fd, buf, sizeof buf)) > 0) tot += n;
    fake_sent = tot; if (rc) *rc = 0x2001;
    return tot == len ? 0 : -1;
}
