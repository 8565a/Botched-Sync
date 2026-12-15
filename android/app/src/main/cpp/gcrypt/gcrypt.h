/* Botched Sync (Android) — a tiny stand-in for libgcrypt.
 *
 * libzune only uses libgcrypt for one thing: the raw RSA decryption in the Zune's
 * MTPZ login (value = a^d mod n). Building all of libgcrypt for Android is a chore,
 * so this provides exactly the calls libzune makes, with a small big-number
 * implementation (gcrypt_shim.c). Not a general crypto library.
 * License: GPL-3.0-or-later */
#ifndef BOTCHED_GCRYPT_SHIM_H
#define BOTCHED_GCRYPT_SHIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GCRYPT_VERSION "1.10.0"

typedef struct gcry_mpi *gcry_mpi_t;
typedef struct gcry_sexp *gcry_sexp_t;
typedef unsigned int gcry_error_t;

enum gcry_mpi_format { GCRYMPI_FMT_NONE = 0, GCRYMPI_FMT_STD = 1, GCRYMPI_FMT_PGP = 2,
                       GCRYMPI_FMT_SSH = 3, GCRYMPI_FMT_HEX = 4, GCRYMPI_FMT_USG = 5 };
enum gcry_ctl_cmds { GCRYCTL_INITIALIZATION_FINISHED = 38, GCRYCTL_INITIALIZATION_FINISHED_P = 40 };

const char *gcry_check_version(const char *req);
gcry_error_t gcry_control(int cmd, ...);

gcry_error_t gcry_mpi_scan(gcry_mpi_t *ret, enum gcry_mpi_format format,
                           const void *buffer, size_t buflen, size_t *nscanned);
gcry_error_t gcry_mpi_print(enum gcry_mpi_format format, unsigned char *buffer,
                            size_t buflen, size_t *nwritten, const gcry_mpi_t a);
unsigned int gcry_mpi_get_nbits(gcry_mpi_t a);
void gcry_mpi_release(gcry_mpi_t a);

/* Only the forms libzune builds: (private-key (rsa (n %m) (e %m) (d %m))),
 * (public-key (rsa (n %m) (e %m))) and (enc-val (flags raw) (rsa (a %m))). */
gcry_error_t gcry_sexp_build(gcry_sexp_t *retsexp, size_t *erroff, const char *format, ...);
void gcry_sexp_release(gcry_sexp_t sexp);
gcry_mpi_t gcry_sexp_nth_mpi(gcry_sexp_t list, int number, int mpifmt);
gcry_error_t gcry_pk_decrypt(gcry_sexp_t *result, gcry_sexp_t data, gcry_sexp_t skey);

#ifdef __cplusplus
}
#endif
#endif
