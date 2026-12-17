/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 */
#ifndef _OPENSSL_BN_H_
#define _OPENSSL_BN_H_

#include <stddef.h>
#include "mbedtls/bignum.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned long BN_ULONG;
#define BN_MASK2 0xffffffffUL

typedef struct bignum_st {
    mbedtls_mpi mpi;
    int         heap_alloc;
} BIGNUM;

typedef struct bignum_ctx {
    int dummy;
} BN_CTX;

BIGNUM   *BN_new(void);
void      BN_init(BIGNUM *a);
void      BN_free(BIGNUM *a);
BIGNUM   *BN_dup(const BIGNUM *a);
BIGNUM   *BN_copy(BIGNUM *a, const BIGNUM *b);

int       BN_zero(BIGNUM *a);
int       BN_one(BIGNUM *a);
int       BN_set_word(BIGNUM *a, BN_ULONG w);
BN_ULONG  BN_get_word(const BIGNUM *a);

int       BN_is_zero(const BIGNUM *a);
int       BN_is_one(const BIGNUM *a);
int       BN_is_negative(const BIGNUM *a);
void      BN_set_negative(BIGNUM *a, int n);
int       BN_cmp(const BIGNUM *a, const BIGNUM *b);

int       BN_num_bits(const BIGNUM *a);
int       BN_num_bytes(const BIGNUM *a);
int       BN_is_bit_set(const BIGNUM *a, int n);
int       BN_mask_bits(BIGNUM *a, int n);

int       BN_rshift(BIGNUM *r, const BIGNUM *a, int n);
int       BN_rshift1(BIGNUM *r, const BIGNUM *a);

int       BN_add(BIGNUM *r, const BIGNUM *a, const BIGNUM *b);
int       BN_sub(BIGNUM *r, const BIGNUM *a, const BIGNUM *b);
int       BN_mul(BIGNUM *r, const BIGNUM *a, const BIGNUM *b, BN_CTX *ctx);
int       BN_div(BIGNUM *dv, BIGNUM *rem, const BIGNUM *m, const BIGNUM *d, BN_CTX *ctx);
int       BN_mod(BIGNUM *rem, const BIGNUM *m, const BIGNUM *d, BN_CTX *ctx);
int       BN_exp(BIGNUM *r, const BIGNUM *a, const BIGNUM *p, BN_CTX *ctx);

int       BN_add_word(BIGNUM *a, BN_ULONG w);
int       BN_mul_word(BIGNUM *a, BN_ULONG w);
BN_ULONG  BN_div_word(BIGNUM *a, BN_ULONG w);

char     *BN_bn2dec(const BIGNUM *a);
void      OPENSSL_free(void *addr);

BN_CTX   *BN_CTX_new(void);
void      BN_CTX_free(BN_CTX *ctx);

#ifdef __cplusplus
}
#endif

#endif /* _OPENSSL_BN_H_ */
