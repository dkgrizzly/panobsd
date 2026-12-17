/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "openssl/bn.h"
#include "openssl/err.h"
#include "mbedtls/error.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_last_openssl_err;

void
_openssl_shim_set_error(int err)
{
    g_last_openssl_err = err;
}

unsigned long
ERR_get_error(void)
{
    int e = g_last_openssl_err;

    g_last_openssl_err = 0;
    if (e < 0)
        e = -e;
    return (unsigned long)e;
}

void
ERR_print_errors_fp(FILE *fp)
{
    char msg[128];

    if (fp == NULL || g_last_openssl_err == 0)
        return;
    mbedtls_strerror(g_last_openssl_err, msg, sizeof(msg));
    fprintf(fp, "TLS error (%d): %s\n", g_last_openssl_err, msg);
    g_last_openssl_err = 0;
}

static void
mpi_from_ulong(mbedtls_mpi *m, BN_ULONG w)
{
    uint8_t be[4];
    uint32_t v = (uint32_t)w;

    be[0] = (uint8_t)(v >> 24);
    be[1] = (uint8_t)(v >> 16);
    be[2] = (uint8_t)(v >> 8);
    be[3] = (uint8_t)(v & 0xFFu);
    mbedtls_mpi_init(m);
    (void)mbedtls_mpi_read_binary(m, be, 4);
}

BIGNUM *
BN_new(void)
{
    BIGNUM *a = (BIGNUM *)calloc(1, sizeof(*a));

    if (a == NULL)
        return NULL;
    mbedtls_mpi_init(&a->mpi);
    a->heap_alloc = 1;
    return a;
}

void
BN_init(BIGNUM *a)
{
    if (a == NULL)
        return;
    memset(a, 0, sizeof(*a));
    mbedtls_mpi_init(&a->mpi);
    a->heap_alloc = 0;
}

void
BN_free(BIGNUM *a)
{
    if (a == NULL)
        return;
    mbedtls_mpi_free(&a->mpi);
    if (a->heap_alloc)
        free(a);
}

BIGNUM *
BN_dup(const BIGNUM *a)
{
    BIGNUM *r;

    if (a == NULL)
        return NULL;
    r = BN_new();
    if (r == NULL)
        return NULL;
    if (mbedtls_mpi_copy(&r->mpi, &a->mpi) != 0) {
        BN_free(r);
        return NULL;
    }
    return r;
}

BIGNUM *
BN_copy(BIGNUM *a, const BIGNUM *b)
{
    int rc;

    if (a == NULL || b == NULL)
        return NULL;
    if (a == b)
        return a;
    rc = mbedtls_mpi_copy(&a->mpi, &b->mpi);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return NULL;
    }
    return a;
}

int
BN_zero(BIGNUM *a)
{
    int rc;

    if (a == NULL)
        return 0;
    rc = mbedtls_mpi_lset(&a->mpi, 0);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_one(BIGNUM *a)
{
    int rc;

    if (a == NULL)
        return 0;
    rc = mbedtls_mpi_lset(&a->mpi, 1);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_set_word(BIGNUM *a, BN_ULONG w)
{
    mbedtls_mpi tmp;
    int rc;

    if (a == NULL)
        return 0;
    mpi_from_ulong(&tmp, w);
    rc = mbedtls_mpi_copy(&a->mpi, &tmp);
    mbedtls_mpi_free(&tmp);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

BN_ULONG
BN_get_word(const BIGNUM *a)
{
    uint8_t be[4];

    if (a == NULL)
        return BN_MASK2;
    if (mbedtls_mpi_bitlen(&a->mpi) > 32)
        return BN_MASK2;
    if (mbedtls_mpi_write_binary(&a->mpi, be, 4) != 0)
        return BN_MASK2;
    return (BN_ULONG)(((uint32_t)be[0] << 24) | ((uint32_t)be[1] << 16) |
                      ((uint32_t)be[2] << 8)  | (uint32_t)be[3]);
}

int
BN_is_zero(const BIGNUM *a)
{
    return (a != NULL && mbedtls_mpi_cmp_int(&a->mpi, 0) == 0);
}

int
BN_is_one(const BIGNUM *a)
{
    return (a != NULL && mbedtls_mpi_cmp_int(&a->mpi, 1) == 0);
}

int
BN_is_negative(const BIGNUM *a)
{
    return (a != NULL && mbedtls_mpi_cmp_int(&a->mpi, 0) < 0);
}

void
BN_set_negative(BIGNUM *a, int n)
{
    if (a == NULL)
        return;
    if (mbedtls_mpi_cmp_int(&a->mpi, 0) == 0) {
        a->mpi.s = 1;
        return;
    }
    a->mpi.s = n ? -1 : 1;
}

int
BN_cmp(const BIGNUM *a, const BIGNUM *b)
{
    return mbedtls_mpi_cmp_mpi(&a->mpi, &b->mpi);
}

int
BN_num_bits(const BIGNUM *a)
{
    return (a != NULL) ? (int)mbedtls_mpi_bitlen(&a->mpi) : 0;
}

int
BN_num_bytes(const BIGNUM *a)
{
    return (BN_num_bits(a) + 7) / 8;
}

int
BN_is_bit_set(const BIGNUM *a, int n)
{
    if (a == NULL || n < 0)
        return 0;
    return mbedtls_mpi_get_bit(&a->mpi, (size_t)n);
}

int
BN_mask_bits(BIGNUM *a, int n)
{
    int bits, i, rc;

    if (a == NULL || n < 0)
        return 0;
    if (n == 0)
        return BN_zero(a);
    bits = (int)mbedtls_mpi_bitlen(&a->mpi);
    for (i = n; i < bits; i++) {
        rc = mbedtls_mpi_set_bit(&a->mpi, (size_t)i, 0);
        if (rc != 0) {
            _openssl_shim_set_error(rc);
            return 0;
        }
    }
    a->mpi.s = 1;
    return 1;
}

int
BN_rshift(BIGNUM *r, const BIGNUM *a, int n)
{
    int rc;

    if (r == NULL || a == NULL || n < 0)
        return 0;
    if (r != a) {
        rc = mbedtls_mpi_copy(&r->mpi, &a->mpi);
        if (rc != 0) {
            _openssl_shim_set_error(rc);
            return 0;
        }
    }
    rc = mbedtls_mpi_shift_r(&r->mpi, (size_t)n);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_rshift1(BIGNUM *r, const BIGNUM *a)
{
    return BN_rshift(r, a, 1);
}

int
BN_add(BIGNUM *r, const BIGNUM *a, const BIGNUM *b)
{
    int rc;

    if (r == NULL || a == NULL || b == NULL)
        return 0;
    rc = mbedtls_mpi_add_mpi(&r->mpi, &a->mpi, &b->mpi);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_sub(BIGNUM *r, const BIGNUM *a, const BIGNUM *b)
{
    int rc;

    if (r == NULL || a == NULL || b == NULL)
        return 0;
    rc = mbedtls_mpi_sub_mpi(&r->mpi, &a->mpi, &b->mpi);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_mul(BIGNUM *r, const BIGNUM *a, const BIGNUM *b, BN_CTX *ctx)
{
    int rc;
    (void)ctx;

    if (r == NULL || a == NULL || b == NULL)
        return 0;
    rc = mbedtls_mpi_mul_mpi(&r->mpi, &a->mpi, &b->mpi);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_div(BIGNUM *dv, BIGNUM *rem, const BIGNUM *m, const BIGNUM *d, BN_CTX *ctx)
{
    mbedtls_mpi q, r;
    int rc;
    (void)ctx;

    if (m == NULL || d == NULL)
        return 0;
    if (mbedtls_mpi_cmp_int(&d->mpi, 0) == 0)
        return 0;
    mbedtls_mpi_init(&q);
    mbedtls_mpi_init(&r);
    rc = mbedtls_mpi_div_mpi(dv ? &q : NULL, rem ? &r : NULL, &m->mpi, &d->mpi);
    if (rc == 0 && dv)
        rc = mbedtls_mpi_copy(&dv->mpi, &q);
    if (rc == 0 && rem)
        rc = mbedtls_mpi_copy(&rem->mpi, &r);
    mbedtls_mpi_free(&q);
    mbedtls_mpi_free(&r);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_mod(BIGNUM *rem, const BIGNUM *m, const BIGNUM *d, BN_CTX *ctx)
{
    return BN_div(NULL, rem, m, d, ctx);
}

int
BN_exp(BIGNUM *r, const BIGNUM *a, const BIGNUM *p, BN_CTX *ctx)
{
    mbedtls_mpi base, exp, res;
    size_t nbits, i;
    int rc = 0;
    (void)ctx;

    if (r == NULL || a == NULL || p == NULL)
        return 0;
    if (mbedtls_mpi_cmp_int(&p->mpi, 0) < 0)
        return 0;

    mbedtls_mpi_init(&base);
    mbedtls_mpi_init(&exp);
    mbedtls_mpi_init(&res);

    if ((rc = mbedtls_mpi_lset(&res, 1)) != 0 ||
        (rc = mbedtls_mpi_copy(&base, &a->mpi)) != 0 ||
        (rc = mbedtls_mpi_copy(&exp, &p->mpi)) != 0)
        goto out;

    nbits = mbedtls_mpi_bitlen(&exp);
    for (i = 0; i < nbits; i++) {
        if (mbedtls_mpi_get_bit(&exp, i)) {
            if ((rc = mbedtls_mpi_mul_mpi(&res, &res, &base)) != 0)
                goto out;
        }
        if (i + 1 < nbits) {
            if ((rc = mbedtls_mpi_mul_mpi(&base, &base, &base)) != 0)
                goto out;
        }
    }
    rc = mbedtls_mpi_copy(&r->mpi, &res);

out:
    mbedtls_mpi_free(&base);
    mbedtls_mpi_free(&exp);
    mbedtls_mpi_free(&res);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_add_word(BIGNUM *a, BN_ULONG w)
{
    mbedtls_mpi mw;
    int rc;

    if (a == NULL)
        return 0;
    if (w == 0)
        return 1;
    mpi_from_ulong(&mw, w);
    rc = mbedtls_mpi_add_mpi(&a->mpi, &a->mpi, &mw);
    mbedtls_mpi_free(&mw);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
BN_mul_word(BIGNUM *a, BN_ULONG w)
{
    mbedtls_mpi mw;
    int rc;

    if (a == NULL)
        return 0;
    if (w == 0)
        return BN_zero(a);
    mpi_from_ulong(&mw, w);
    rc = mbedtls_mpi_mul_mpi(&a->mpi, &a->mpi, &mw);
    mbedtls_mpi_free(&mw);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

BN_ULONG
BN_div_word(BIGNUM *a, BN_ULONG w)
{
    mbedtls_mpi mw, q, r;
    uint8_t be[4];
    int rc;

    if (a == NULL || w == 0)
        return BN_MASK2;
    mpi_from_ulong(&mw, w);
    mbedtls_mpi_init(&q);
    mbedtls_mpi_init(&r);
    rc = mbedtls_mpi_div_mpi(&q, &r, &a->mpi, &mw);
    if (rc == 0)
        rc = mbedtls_mpi_copy(&a->mpi, &q);
    if (rc == 0)
        rc = mbedtls_mpi_write_binary(&r, be, 4);
    mbedtls_mpi_free(&mw);
    mbedtls_mpi_free(&q);
    mbedtls_mpi_free(&r);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return BN_MASK2;
    }
    return (BN_ULONG)(((uint32_t)be[0] << 24) | ((uint32_t)be[1] << 16) |
                      ((uint32_t)be[2] << 8)  | (uint32_t)be[3]);
}

char *
BN_bn2dec(const BIGNUM *a)
{
    size_t bits, dec_cap, olen = 0;
    char *buf;
    int rc;

    if (a == NULL)
        return NULL;
    bits = mbedtls_mpi_bitlen(&a->mpi);
    dec_cap = (bits / 3) + 16;
    buf = (char *)malloc(dec_cap);
    if (buf == NULL)
        return NULL;
    rc = mbedtls_mpi_write_string(&a->mpi, 10, buf, dec_cap, &olen);
    if (rc == MBEDTLS_ERR_MPI_BUFFER_TOO_SMALL) {
        char *nbuf = (char *)realloc(buf, olen);
        if (nbuf == NULL) {
            free(buf);
            return NULL;
        }
        buf = nbuf;
        rc = mbedtls_mpi_write_string(&a->mpi, 10, buf, olen, &olen);
    }
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        free(buf);
        return NULL;
    }
    return buf;
}

void
OPENSSL_free(void *addr)
{
    free(addr);
}

BN_CTX *
BN_CTX_new(void)
{
    return (BN_CTX *)calloc(1, sizeof(BN_CTX));
}

void
BN_CTX_free(BN_CTX *ctx)
{
    free(ctx);
}
