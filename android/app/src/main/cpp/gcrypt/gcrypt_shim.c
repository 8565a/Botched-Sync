/* Botched Sync (Android) — see gcrypt.h. Big numbers as 32-bit words, least
 * significant first; RSA keys up to 4096 bits.
 * License: GPL-3.0-or-later */
#include "gcrypt.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define WORDS 130   /* 4096 bits + room */

struct gcry_mpi { int n; uint32_t w[WORDS]; };   /* n = words in use */
struct gcry_sexp { int kind; gcry_mpi_t m[3]; };  /* 1 private (n,e,d), 2 public (n,e), 3 enc-val (a), 4 value */

static gcry_mpi_t mpi_new(void) { return calloc(1, sizeof(struct gcry_mpi)); }
static void trim(gcry_mpi_t a) { while (a->n > 0 && a->w[a->n - 1] == 0) a->n--; }
static gcry_mpi_t mpi_copy(gcry_mpi_t a) { gcry_mpi_t r = mpi_new(); if (r && a) *r = *a; return r; }

const char *gcry_check_version(const char *req) { (void)req; return GCRYPT_VERSION; }
gcry_error_t gcry_control(int cmd, ...) { return cmd == GCRYCTL_INITIALIZATION_FINISHED_P ? 1 : 0; }

static void put_byte(gcry_mpi_t a, int idx, unsigned v)   /* idx 0 = least significant byte */
{
    if (idx / 4 >= WORDS) return;
    a->w[idx / 4] |= (uint32_t)v << (8 * (idx % 4));
    if (idx / 4 + 1 > a->n) a->n = idx / 4 + 1;
}

gcry_error_t gcry_mpi_scan(gcry_mpi_t *ret, enum gcry_mpi_format format,
                           const void *buffer, size_t buflen, size_t *nscanned)
{
    gcry_mpi_t a = mpi_new();
    if (!a) return 1;
    const unsigned char *b = buffer;
    if (format == GCRYMPI_FMT_HEX) {
        size_t len = strlen((const char *)b);
        int digit = 0;
        for (size_t i = len; i-- > 0;) {
            unsigned c = b[i], v;
            if (c >= '0' && c <= '9') v = c - '0';
            else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
            else continue;
            if (digit / 8 < WORDS) {
                a->w[digit / 8] |= (uint32_t)v << (4 * (digit % 8));
                if (digit / 8 + 1 > a->n) a->n = digit / 8 + 1;
            }
            digit++;
        }
        if (nscanned) *nscanned = len;
    } else {   /* USG / STD: big-endian bytes */
        for (size_t i = 0; i < buflen; i++)
            put_byte(a, (int)(buflen - 1 - i), b[i]);
        if (nscanned) *nscanned = buflen;
    }
    trim(a);
    *ret = a;
    return 0;
}

unsigned int gcry_mpi_get_nbits(gcry_mpi_t a)
{
    if (!a || a->n == 0) return 0;
    uint32_t top = a->w[a->n - 1];
    unsigned bits = 0;
    while (top) { bits++; top >>= 1; }
    return (unsigned)(a->n - 1) * 32 + bits;
}

gcry_error_t gcry_mpi_print(enum gcry_mpi_format format, unsigned char *buffer,
                            size_t buflen, size_t *nwritten, const gcry_mpi_t a)
{
    (void)format;
    size_t bytes = (gcry_mpi_get_nbits(a) + 7) / 8;
    if (nwritten) *nwritten = bytes;
    if (!buffer) return 0;
    if (bytes > buflen) return 1;
    for (size_t i = 0; i < bytes; i++) {
        size_t idx = bytes - 1 - i;   /* most significant first */
        buffer[i] = (unsigned char)(a->w[idx / 4] >> (8 * (idx % 4)));
    }
    return 0;
}

void gcry_mpi_release(gcry_mpi_t a) { free(a); }

/* ---- arithmetic: r = (x * y) mod m, all < m ---- */

static int cmp_n(const uint32_t *a, const uint32_t *b, int n)
{
    for (int i = n; i-- > 0;)
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    return 0;
}

static void sub_n(uint32_t *a, const uint32_t *b, int n)   /* a -= b */
{
    uint64_t borrow = 0;
    for (int i = 0; i < n; i++) {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        a[i] = (uint32_t)d;
        borrow = (d >> 63) & 1;
    }
}

/* x * y mod m by shift-and-subtract over the product's bits. Slow but small and
 * plenty for one RSA decryption per connection. */
static void mulmod(uint32_t *r, const uint32_t *x, const uint32_t *y, const uint32_t *m, int n)
{
    uint32_t prod[2 * WORDS];
    memset(prod, 0, sizeof(uint32_t) * 2 * n);
    for (int i = 0; i < n; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < n; j++) {
            uint64_t t = (uint64_t)x[i] * y[j] + prod[i + j] + carry;
            prod[i + j] = (uint32_t)t;
            carry = t >> 32;
        }
        prod[i + n] = (uint32_t)carry;
    }
    uint32_t acc[WORDS + 1];
    memset(acc, 0, sizeof(uint32_t) * (n + 1));
    for (int bit = 2 * n * 32; bit-- > 0;) {
        /* acc = acc*2 + bit */
        uint32_t carry = (prod[bit / 32] >> (bit % 32)) & 1;
        for (int i = 0; i <= n; i++) {
            uint32_t nc = acc[i] >> 31;
            acc[i] = (acc[i] << 1) | carry;
            carry = nc;
        }
        uint32_t mm[WORDS + 1];
        memcpy(mm, m, sizeof(uint32_t) * n);
        mm[n] = 0;
        if (cmp_n(acc, mm, n + 1) >= 0)
            sub_n(acc, mm, n + 1);
    }
    memcpy(r, acc, sizeof(uint32_t) * n);
}

static gcry_mpi_t powmod(gcry_mpi_t base, gcry_mpi_t exp, gcry_mpi_t mod)
{
    int n = mod->n;
    gcry_mpi_t r = mpi_new();
    if (!r || n == 0) return r;
    uint32_t b[WORDS], acc[WORDS];
    memset(b, 0, sizeof b);
    memset(acc, 0, sizeof acc);
    /* b = base mod m (base < m for RSA, but be safe) */
    {
        uint32_t one[WORDS];
        memset(one, 0, sizeof one);
        one[0] = 1;
        uint32_t bb[WORDS];
        memset(bb, 0, sizeof bb);
        memcpy(bb, base->w, sizeof(uint32_t) * (base->n < n ? base->n : n));
        if (base->n > n) {   /* reduce a longer base the slow way */
            memset(bb, 0, sizeof bb);
            for (int bit = base->n * 32; bit-- > 0;) {
                uint32_t carry = (base->w[bit / 32] >> (bit % 32)) & 1;
                uint32_t t[WORDS + 1];
                memcpy(t, bb, sizeof(uint32_t) * n);
                t[n] = 0;
                for (int i = 0; i <= n; i++) { uint32_t nc = t[i] >> 31; t[i] = (t[i] << 1) | carry; carry = nc; }
                uint32_t mm[WORDS + 1];
                memcpy(mm, mod->w, sizeof(uint32_t) * n);
                mm[n] = 0;
                if (cmp_n(t, mm, n + 1) >= 0) sub_n(t, mm, n + 1);
                memcpy(bb, t, sizeof(uint32_t) * n);
            }
        } else if (cmp_n(bb, mod->w, n) >= 0) {
            sub_n(bb, mod->w, n);
        }
        mulmod(b, bb, one, mod->w, n);
    }
    acc[0] = 1;
    for (int bit = (int)gcry_mpi_get_nbits(exp); bit-- > 0;) {
        mulmod(acc, acc, acc, mod->w, n);
        if ((exp->w[bit / 32] >> (bit % 32)) & 1)
            mulmod(acc, acc, b, mod->w, n);
    }
    memcpy(r->w, acc, sizeof(uint32_t) * n);
    r->n = n;
    trim(r);
    return r;
}

/* ---- s-expressions (only libzune's) ---- */

gcry_error_t gcry_sexp_build(gcry_sexp_t *retsexp, size_t *erroff, const char *format, ...)
{
    (void)erroff;
    gcry_sexp_t s = calloc(1, sizeof(struct gcry_sexp));
    if (!s) return 1;
    int count = 0;
    if (strncmp(format, "(private-key", 12) == 0) { s->kind = 1; count = 3; }
    else if (strncmp(format, "(public-key", 11) == 0) { s->kind = 2; count = 2; }
    else if (strncmp(format, "(enc-val", 8) == 0) { s->kind = 3; count = 1; }
    else { free(s); return 1; }
    va_list ap;
    va_start(ap, format);
    for (int i = 0; i < count; i++)
        s->m[i] = mpi_copy(va_arg(ap, gcry_mpi_t));
    va_end(ap);
    *retsexp = s;
    return 0;
}

void gcry_sexp_release(gcry_sexp_t s)
{
    if (!s) return;
    for (int i = 0; i < 3; i++) free(s->m[i]);
    free(s);
}

gcry_mpi_t gcry_sexp_nth_mpi(gcry_sexp_t list, int number, int mpifmt)
{
    (void)number; (void)mpifmt;
    return list && list->kind == 4 ? mpi_copy(list->m[0]) : NULL;   /* "(value %m)": the value */
}

gcry_error_t gcry_pk_decrypt(gcry_sexp_t *result, gcry_sexp_t data, gcry_sexp_t skey)
{
    if (!data || data->kind != 3 || !skey || skey->kind != 1) return 1;
    gcry_sexp_t r = calloc(1, sizeof(struct gcry_sexp));
    if (!r) return 1;
    r->kind = 4;
    /* private key: m[0] = n, m[1] = e, m[2] = d */
    r->m[0] = powmod(data->m[0], skey->m[2], skey->m[0]);
    *result = r;
    return 0;
}
