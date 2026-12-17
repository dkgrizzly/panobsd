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

#include "mbedtls/aes.h"
#include "mbedtls/gcm.h"
#include "mbedtls/chacha20.h"
#include "mbedtls/platform_util.h"

#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#ifdef PANOBSD_DEV_CRYPTO
#include <sys/ioctl.h>
#include <machine/cryptoio.h>

static int g_crypto_fd = -1;
static int g_crypto_inited = 0;
static uint32_t g_hw_caps = 0u;

static void
dev_crypto_ensure(void)
{
    struct pano_crypto_caps caps;

    if (g_crypto_inited)
        return;
    g_crypto_inited = 1;
    g_crypto_fd = open("/dev/crypto", O_RDONLY);
    if (g_crypto_fd < 0)
        return;
    (void)fcntl(g_crypto_fd, F_SETFD, FD_CLOEXEC);
    memset(&caps, 0, sizeof(caps));
    if (ioctl(g_crypto_fd, CRYPTOIO_GET_CAPS, &caps) < 0) {
        close(g_crypto_fd);
        g_crypto_fd = -1;
        return;
    }
    g_hw_caps = caps.caps;
}
#endif

static uint32_t
alt_get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void
alt_put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t
alt_get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void
alt_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void
alt_zero(void *dst, size_t n)
{
    mbedtls_platform_zeroize(dst, n);
}

/* ========================================================================= */
/* Software AES Fallback (FIPS-197: 128/192/256-bit Enc & Dec)               */
/* ========================================================================= */
static const uint8_t AES_SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t AES_ISBOX[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
};

static uint8_t
aes_xt(uint8_t x)
{
    return (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1Bu : 0u));
}

static uint8_t
aes_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0u;

    for (int i = 0; i < 8; i++) {
        if (b & 1u)
            r ^= a;
        a = aes_xt(a);
        b >>= 1;
    }
    return r;
}

static void
sw_aes_expand_enc(mbedtls_aes_context *ctx)
{
    uint32_t nk = ctx->key_bits / 32u;
    uint32_t nr = (uint32_t)ctx->nr;
    uint32_t total = 4u * (nr + 1u);
    static const uint32_t rcon[11] = {
        0x01000000u,0x02000000u,0x04000000u,0x08000000u,0x10000000u,
        0x20000000u,0x40000000u,0x80000000u,0x1b000000u,0x36000000u,0x6c000000u
    };

    for (uint32_t i = 0u; i < nk; i++)
        ctx->sw_rk[i] = ctx->key_words[i];
    for (uint32_t i = nk; i < total; i++) {
        uint32_t t = ctx->sw_rk[i - 1u];
        if ((i % nk) == 0u) {
            t = ((uint32_t)AES_SBOX[(t >> 16) & 0xFFu] << 24) |
                ((uint32_t)AES_SBOX[(t >> 8)  & 0xFFu] << 16) |
                ((uint32_t)AES_SBOX[ t        & 0xFFu] << 8)  |
                ((uint32_t)AES_SBOX[(t >> 24) & 0xFFu]);
            t ^= rcon[(i / nk) - 1u];
        } else if (nk > 6u && (i % nk) == 4u) {
            t = ((uint32_t)AES_SBOX[(t >> 24) & 0xFFu] << 24) |
                ((uint32_t)AES_SBOX[(t >> 16) & 0xFFu] << 16) |
                ((uint32_t)AES_SBOX[(t >> 8)  & 0xFFu] << 8)  |
                ((uint32_t)AES_SBOX[ t        & 0xFFu]);
        }
        ctx->sw_rk[i] = ctx->sw_rk[i - nk] ^ t;
    }
    ctx->sw_ready = 1u;
}

static void
sw_add_rk(uint8_t s[16], const uint32_t *rk)
{
    for (int c = 0; c < 4; c++) {
        uint32_t w = rk[c];
        s[c * 4 + 0] ^= (uint8_t)(w >> 24);
        s[c * 4 + 1] ^= (uint8_t)(w >> 16);
        s[c * 4 + 2] ^= (uint8_t)(w >> 8);
        s[c * 4 + 3] ^= (uint8_t)(w & 0xFFu);
    }
}

static void
sw_aes_enc_block(mbedtls_aes_context *ctx, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];

    if (!ctx->sw_ready)
        sw_aes_expand_enc(ctx);
    memcpy(s, in, 16);
    sw_add_rk(s, ctx->sw_rk);
    for (int r = 1; r <= ctx->nr; r++) {
        uint8_t t;
        for (int i = 0; i < 16; i++)
            s[i] = AES_SBOX[s[i]];
        t = s[1]; s[1] = s[5]; s[5] = s[9]; s[9] = s[13]; s[13] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[15]; s[15] = s[11]; s[11] = s[7]; s[7] = s[3]; s[3] = t;
        if (r < ctx->nr) {
            for (int c = 0; c < 4; c++) {
                uint8_t *p = &s[c * 4];
                uint8_t a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
                uint8_t tm = a0 ^ a1 ^ a2 ^ a3;
                p[0] ^= tm ^ aes_xt(a0 ^ a1);
                p[1] ^= tm ^ aes_xt(a1 ^ a2);
                p[2] ^= tm ^ aes_xt(a2 ^ a3);
                p[3] ^= tm ^ aes_xt(a3 ^ a0);
            }
        }
        sw_add_rk(s, ctx->sw_rk + (uint32_t)(r * 4));
    }
    memcpy(out, s, 16);
}

static void
sw_aes_dec_block(mbedtls_aes_context *ctx, const uint8_t in[16], uint8_t out[16])
{
    uint8_t s[16];

    if (!ctx->sw_ready)
        sw_aes_expand_enc(ctx);
    memcpy(s, in, 16);
    sw_add_rk(s, ctx->sw_rk + (uint32_t)(ctx->nr * 4));
    for (int r = ctx->nr - 1; r >= 0; r--) {
        uint8_t t;
        t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
        for (int i = 0; i < 16; i++)
            s[i] = AES_ISBOX[s[i]];
        sw_add_rk(s, ctx->sw_rk + (uint32_t)(r * 4));
        if (r > 0) {
            for (int c = 0; c < 4; c++) {
                uint8_t *p = &s[c * 4];
                uint8_t a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3];
                p[0] = aes_mul(a0, 14) ^ aes_mul(a1, 11) ^ aes_mul(a2, 13) ^ aes_mul(a3, 9);
                p[1] = aes_mul(a0, 9)  ^ aes_mul(a1, 14) ^ aes_mul(a2, 11) ^ aes_mul(a3, 13);
                p[2] = aes_mul(a0, 13) ^ aes_mul(a1, 9)  ^ aes_mul(a2, 14) ^ aes_mul(a3, 11);
                p[3] = aes_mul(a0, 11) ^ aes_mul(a1, 13) ^ aes_mul(a2, 9)  ^ aes_mul(a3, 14);
            }
        }
    }
    memcpy(out, s, 16);
}

void
mbedtls_aes_init(mbedtls_aes_context *ctx)
{
    if (ctx)
        alt_zero(ctx, sizeof(*ctx));
}

void
mbedtls_aes_free(mbedtls_aes_context *ctx)
{
    if (ctx)
        alt_zero(ctx, sizeof(*ctx));
}

static int
aes_setkey_common(mbedtls_aes_context *ctx, const unsigned char *key,
                  unsigned int keybits, uint8_t dir)
{
    uint32_t nw;

    if (!ctx || !key || (keybits != 128u && keybits != 192u && keybits != 256u))
        return MBEDTLS_ERR_AES_INVALID_KEY_LENGTH;
    alt_zero(ctx, sizeof(*ctx));
    ctx->nr       = (keybits == 128u) ? 10 : ((keybits == 192u) ? 12 : 14);
    ctx->key_bits = keybits;
    ctx->dir      = dir;
    nw = keybits / 32u;
    memcpy(ctx->key_bytes, key, keybits / 8u);
    for (uint32_t i = 0u; i < nw; i++)
        ctx->key_words[i] = alt_get_be32(key + i * 4u);
    return 0;
}

int
mbedtls_aes_setkey_enc(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits)
{
    return aes_setkey_common(ctx, key, keybits, MBEDTLS_AES_ENCRYPT);
}

int
mbedtls_aes_setkey_dec(mbedtls_aes_context *ctx, const unsigned char *key, unsigned int keybits)
{
    return aes_setkey_common(ctx, key, keybits, MBEDTLS_AES_DECRYPT);
}

static int
aes_crypt_ecb_multi(mbedtls_aes_context *ctx, int mode, const uint8_t *input,
                    uint8_t *output, size_t len)
{
#ifdef PANOBSD_DEV_CRYPTO
    dev_crypto_ensure();
    if (g_crypto_fd >= 0 && (g_hw_caps & PANO_CRYPTO_CAP_AES) != 0u &&
        (ctx->key_bits == 128u || ctx->key_bits == 256u) &&
        (mode == MBEDTLS_AES_ENCRYPT || (g_hw_caps & PANO_CRYPTO_CAP_AES_DEC) != 0u)) {
        size_t off = 0u;
        int hw_ok = 1;
        while (off < len) {
            struct pano_crypto_aes req;
            size_t chunk = len - off;
            if (chunk > PANO_CRYPTO_MAX_DATA)
                chunk = PANO_CRYPTO_MAX_DATA;
            memcpy(req.key, ctx->key_bytes, ctx->key_bits / 8u);
            if (ctx->key_bits == 128u)
                memset(req.key + 16, 0, 16);
            req.keybits = ctx->key_bits;
            req.enc     = (mode == MBEDTLS_AES_ENCRYPT) ? 1u : 0u;
            req.len     = (u_int32_t)chunk;
            req.in      = input + off;
            req.out     = output + off;
            if (ioctl(g_crypto_fd, CRYPTOIO_AES_ECB, &req) < 0) {
                hw_ok = 0;
                break;
            }
            off += chunk;
        }
        if (hw_ok)
            return 0;
    }
#endif
    for (size_t off = 0u; off < len; off += 16u) {
        if (mode == MBEDTLS_AES_ENCRYPT)
            sw_aes_enc_block(ctx, input + off, output + off);
        else
            sw_aes_dec_block(ctx, input + off, output + off);
    }
    return 0;
}

int
mbedtls_aes_crypt_ecb(mbedtls_aes_context *ctx, int mode,
                      const unsigned char input[16], unsigned char output[16])
{
    if (!ctx || !input || !output)
        return MBEDTLS_ERR_AES_BAD_INPUT_DATA;
    return aes_crypt_ecb_multi(ctx, mode, input, output, 16u);
}

/* ========================================================================= */
/* AES-GCM Backend (/dev/crypto HW GCM/GHASH + SW Fallback)                  */
/* ========================================================================= */
static void
sw_ghash_mul_block(uint32_t y[4], const uint32_t h[4], const uint32_t x[4])
{
    uint32_t p[4] = { y[0] ^ x[0], y[1] ^ x[1], y[2] ^ x[2], y[3] ^ x[3] };
    uint32_t z[4] = { 0u, 0u, 0u, 0u };
    uint32_t v[4] = { h[0], h[1], h[2], h[3] };

    for (int i = 0; i < 128; i++) {
        uint32_t lsb = v[3] & 1u;
        if (p[0] & 0x80000000u) {
            z[0] ^= v[0]; z[1] ^= v[1]; z[2] ^= v[2]; z[3] ^= v[3];
        }
        v[3] = (v[3] >> 1) | (v[2] << 31);
        v[2] = (v[2] >> 1) | (v[1] << 31);
        v[1] = (v[1] >> 1) | (v[0] << 31);
        v[0] = (v[0] >> 1);
        if (lsb)
            v[0] ^= 0xE1000000u;
        p[0] = (p[0] << 1) | (p[1] >> 31);
        p[1] = (p[1] << 1) | (p[2] >> 31);
        p[2] = (p[2] << 1) | (p[3] >> 31);
        p[3] = (p[3] << 1);
    }
    y[0] = z[0]; y[1] = z[1]; y[2] = z[2]; y[3] = z[3];
}

static void
ghash_step_blocks(mbedtls_gcm_context *ctx, const uint8_t *blks, size_t nbytes)
{
#ifdef PANOBSD_DEV_CRYPTO
    dev_crypto_ensure();
    if (g_crypto_fd >= 0 && (g_hw_caps & PANO_CRYPTO_CAP_GHASH) != 0u && nbytes > 0u) {
        size_t off = 0u;
        while (off < nbytes) {
            struct pano_crypto_ghash req;
            size_t chunk = nbytes - off;
            if (chunk > PANO_CRYPTO_MAX_DATA)
                chunk = PANO_CRYPTO_MAX_DATA;
            memcpy(req.h, ctx->h_bytes, 16u);
            memcpy(req.y, ctx->y_bytes, 16u);
            req.data = blks + off;
            req.len  = (u_int32_t)chunk;
            if (ioctl(g_crypto_fd, CRYPTOIO_GHASH, &req) < 0)
                break;
            memcpy(ctx->y_bytes, req.y, 16u);
            for (uint32_t i = 0u; i < 4u; i++)
                ctx->y_words[i] = alt_get_be32(ctx->y_bytes + i * 4u);
            off += chunk;
        }
        if (off == nbytes)
            return;
    }
#endif
    for (size_t off = 0u; off < nbytes; off += 16u) {
        uint32_t x[4] = {
            alt_get_be32(blks + off + 0), alt_get_be32(blks + off + 4),
            alt_get_be32(blks + off + 8), alt_get_be32(blks + off + 12)
        };
        sw_ghash_mul_block(ctx->y_words, ctx->h_words, x);
    }
    for (uint32_t i = 0u; i < 4u; i++)
        alt_put_be32(ctx->y_bytes + i * 4u, ctx->y_words[i]);
}

static void
gcm_inc32(uint8_t ctr[16])
{
    uint32_t v = alt_get_be32(ctr + 12) + 1u;
    alt_put_be32(ctr + 12, v);
}

void
mbedtls_gcm_init(mbedtls_gcm_context *ctx)
{
    if (!ctx)
        return;
    alt_zero(ctx, sizeof(*ctx));
    mbedtls_aes_init(&ctx->aes);
}

void
mbedtls_gcm_free(mbedtls_gcm_context *ctx)
{
    if (!ctx)
        return;
    mbedtls_aes_free(&ctx->aes);
    alt_zero(ctx, sizeof(*ctx));
}

int
mbedtls_gcm_setkey(mbedtls_gcm_context *ctx, mbedtls_cipher_id_t cipher,
                   const unsigned char *key, unsigned int keybits)
{
    uint8_t zero16[16];
    int rc;

    if (!ctx || cipher != MBEDTLS_CIPHER_ID_AES)
        return MBEDTLS_ERR_GCM_BAD_INPUT;
    rc = mbedtls_aes_setkey_enc(&ctx->aes, key, keybits);
    if (rc != 0)
        return rc;
    memset(zero16, 0, sizeof(zero16));
    rc = mbedtls_aes_crypt_ecb(&ctx->aes, MBEDTLS_AES_ENCRYPT, zero16, ctx->h_bytes);
    if (rc != 0)
        return rc;
    for (uint32_t i = 0u; i < 4u; i++)
        ctx->h_words[i] = alt_get_be32(ctx->h_bytes + i * 4u);
    return 0;
}

int
mbedtls_gcm_starts(mbedtls_gcm_context *ctx, int mode,
                   const unsigned char *iv, size_t iv_len)
{
    if (!ctx || !iv || iv_len == 0u)
        return MBEDTLS_ERR_GCM_BAD_INPUT;
    ctx->mode     = (uint8_t)mode;
    ctx->aad_len  = 0u;
    ctx->data_len = 0u;
    ctx->buf_pos  = 0u;
    ctx->aad_done = 0u;
    memset(ctx->y_words, 0, sizeof(ctx->y_words));
    memset(ctx->y_bytes, 0, sizeof(ctx->y_bytes));

    if (iv_len == 12u) {
        memcpy(ctx->j0, iv, 12u);
        ctx->j0[12] = 0u; ctx->j0[13] = 0u; ctx->j0[14] = 0u; ctx->j0[15] = 1u;
    } else {
        size_t full = iv_len & ~((size_t)15u);
        uint8_t tmp[16];
        uint64_t iv_bits = (uint64_t)iv_len * 8u;

        if (full > 0u)
            ghash_step_blocks(ctx, iv, full);
        if (full < iv_len) {
            memset(tmp, 0, 16u);
            memcpy(tmp, iv + full, iv_len - full);
            ghash_step_blocks(ctx, tmp, 16u);
        }
        memset(tmp, 0, 8u);
        alt_put_be32(tmp + 8,  (uint32_t)((iv_bits >> 32) & 0xFFFFFFFFu));
        alt_put_be32(tmp + 12, (uint32_t)(iv_bits & 0xFFFFFFFFu));
        ghash_step_blocks(ctx, tmp, 16u);
        memcpy(ctx->j0, ctx->y_bytes, 16u);
        memset(ctx->y_words, 0, sizeof(ctx->y_words));
        memset(ctx->y_bytes, 0, sizeof(ctx->y_bytes));
    }
    memcpy(ctx->ctr, ctx->j0, 16u);
    gcm_inc32(ctx->ctr);
    return 0;
}

int
mbedtls_gcm_update_ad(mbedtls_gcm_context *ctx, const unsigned char *add, size_t add_len)
{
    size_t i = 0u;

    if (!ctx || (add_len > 0u && !add) || ctx->aad_done)
        return MBEDTLS_ERR_GCM_BAD_INPUT;
    ctx->aad_len += (uint64_t)add_len;
    if (ctx->buf_pos > 0u && add_len > 0u) {
        size_t take = 16u - ctx->buf_pos;
        if (take > add_len)
            take = add_len;
        memcpy(ctx->buf + ctx->buf_pos, add, take);
        ctx->buf_pos += (uint32_t)take;
        i += take;
        if (ctx->buf_pos == 16u) {
            ghash_step_blocks(ctx, ctx->buf, 16u);
            ctx->buf_pos = 0u;
        }
    }
    if (add_len - i >= 16u) {
        size_t full = (add_len - i) & ~((size_t)15u);
        ghash_step_blocks(ctx, add + i, full);
        i += full;
    }
    if (i < add_len) {
        memcpy(ctx->buf, add + i, add_len - i);
        ctx->buf_pos = (uint32_t)(add_len - i);
    }
    return 0;
}

static void
gcm_flush_aad(mbedtls_gcm_context *ctx)
{
    if (!ctx->aad_done) {
        if (ctx->buf_pos > 0u) {
            memset(ctx->buf + ctx->buf_pos, 0, 16u - ctx->buf_pos);
            ghash_step_blocks(ctx, ctx->buf, 16u);
            ctx->buf_pos = 0u;
        }
        ctx->aad_done = 1u;
    }
}

int
mbedtls_gcm_update(mbedtls_gcm_context *ctx,
                   const unsigned char *input, size_t input_length,
                   unsigned char *output, size_t output_size, size_t *output_length)
{
    uint8_t ctr_blks[1024];
    uint8_t gbuf[1024];
    size_t i = 0u;

    if (!ctx || !output_length || (input_length > 0u && (!input || !output)) || output_size < input_length)
        return MBEDTLS_ERR_GCM_BAD_INPUT;
    gcm_flush_aad(ctx);
    ctx->data_len += (uint64_t)input_length;

    while (i < input_length) {
        size_t rem = input_length - i;
        if (rem >= 16u && ctx->buf_pos == 0u) {
            size_t chunk_full = rem & ~((size_t)15u);
            if (chunk_full > sizeof(ctr_blks))
                chunk_full = sizeof(ctr_blks);
            for (size_t off = 0u; off < chunk_full; off += 16u) {
                memcpy(ctr_blks + off, ctx->ctr, 16u);
                gcm_inc32(ctx->ctr);
            }
            aes_crypt_ecb_multi(&ctx->aes, MBEDTLS_AES_ENCRYPT, ctr_blks, ctr_blks, chunk_full);
            for (size_t k = 0u; k < chunk_full; k++) {
                uint8_t pt_or_ct = input[i + k];
                uint8_t out_b    = pt_or_ct ^ ctr_blks[k];
                output[i + k]    = out_b;
                gbuf[k]          = (ctx->mode == MBEDTLS_GCM_ENCRYPT) ? out_b : pt_or_ct;
            }
            ghash_step_blocks(ctx, gbuf, chunk_full);
            i += chunk_full;
        } else {
            uint8_t ks[16];
            size_t take = (rem < 16u) ? rem : 16u;
            int rc = mbedtls_aes_crypt_ecb(&ctx->aes, MBEDTLS_AES_ENCRYPT, ctx->ctr, ks);
            if (rc != 0)
                return rc;
            gcm_inc32(ctx->ctr);
            for (size_t k = 0u; k < take; k++) {
                uint8_t pt_or_ct = input[i + k];
                uint8_t out_b    = pt_or_ct ^ ks[k];
                output[i + k]    = out_b;
                ctx->buf[ctx->buf_pos++] = (ctx->mode == MBEDTLS_GCM_ENCRYPT) ? out_b : pt_or_ct;
                if (ctx->buf_pos == 16u) {
                    ghash_step_blocks(ctx, ctx->buf, 16u);
                    ctx->buf_pos = 0u;
                }
            }
            alt_zero(ks, sizeof(ks));
            i += take;
        }
    }
    alt_zero(ctr_blks, sizeof(ctr_blks));
    alt_zero(gbuf, sizeof(gbuf));
    *output_length = input_length;
    return 0;
}

int
mbedtls_gcm_finish(mbedtls_gcm_context *ctx,
                   unsigned char *output, size_t output_size, size_t *output_length,
                   unsigned char *tag, size_t tag_len)
{
    uint8_t len_blk[16];
    uint8_t s0[16];
    uint64_t abits, dbits;
    int rc;

    (void)output;
    (void)output_size;
    if (!ctx || !output_length || !tag || tag_len < 4u || tag_len > 16u)
        return MBEDTLS_ERR_GCM_BAD_INPUT;
    *output_length = 0u;
    gcm_flush_aad(ctx);
    if (ctx->buf_pos > 0u) {
        memset(ctx->buf + ctx->buf_pos, 0, 16u - ctx->buf_pos);
        ghash_step_blocks(ctx, ctx->buf, 16u);
        ctx->buf_pos = 0u;
    }

    abits = ctx->aad_len * 8u;
    dbits = ctx->data_len * 8u;
    alt_put_be32(len_blk + 0,  (uint32_t)((abits >> 32) & 0xFFFFFFFFu));
    alt_put_be32(len_blk + 4,  (uint32_t)(abits & 0xFFFFFFFFu));
    alt_put_be32(len_blk + 8,  (uint32_t)((dbits >> 32) & 0xFFFFFFFFu));
    alt_put_be32(len_blk + 12, (uint32_t)(dbits & 0xFFFFFFFFu));
    ghash_step_blocks(ctx, len_blk, 16u);

    rc = mbedtls_aes_crypt_ecb(&ctx->aes, MBEDTLS_AES_ENCRYPT, ctx->j0, s0);
    if (rc != 0)
        return rc;
    for (size_t i = 0u; i < tag_len; i++)
        tag[i] = ctx->y_bytes[i] ^ s0[i];
    alt_zero(s0, sizeof(s0));
    return 0;
}

int
mbedtls_gcm_crypt_and_tag(mbedtls_gcm_context *ctx, int mode, size_t length,
                          const unsigned char *iv, size_t iv_len,
                          const unsigned char *add, size_t add_len,
                          const unsigned char *input, unsigned char *output,
                          size_t tag_len, unsigned char *tag)
{
    size_t olen = 0u;
    int rc;

    if (!ctx || !iv || iv_len == 0u || !tag || tag_len < 4u || tag_len > 16u)
        return MBEDTLS_ERR_GCM_BAD_INPUT;

#ifdef PANOBSD_DEV_CRYPTO
    dev_crypto_ensure();
    if (g_crypto_fd >= 0 &&
        (g_hw_caps & (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH)) ==
            (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH) &&
        (ctx->aes.key_bits == 128u || ctx->aes.key_bits == 256u) &&
        iv_len <= PANO_CRYPTO_MAX_DATA && add_len <= PANO_CRYPTO_MAX_DATA &&
        length <= PANO_CRYPTO_MAX_DATA) {
        struct pano_crypto_gcm req;
        memset(&req, 0, sizeof(req));
        memcpy(req.key, ctx->aes.key_bytes, ctx->aes.key_bits / 8u);
        req.keybits = ctx->aes.key_bits;
        req.encrypt = (mode == MBEDTLS_GCM_ENCRYPT) ? 1u : 0u;
        req.iv      = iv;
        req.iv_len  = (u_int32_t)iv_len;
        req.aad     = add;
        req.aad_len = (u_int32_t)add_len;
        req.in      = input;
        req.out     = output;
        req.len     = (u_int32_t)length;
        req.tag_len = (u_int32_t)tag_len;
        if (mode == MBEDTLS_GCM_DECRYPT)
            memcpy(req.tag, tag, tag_len);
        if (ioctl(g_crypto_fd, CRYPTOIO_GCM_CRYPT, &req) == 0) {
            if (mode == MBEDTLS_GCM_ENCRYPT)
                memcpy(tag, req.tag, tag_len);
            alt_zero(&req, sizeof(req));
            return 0;
        }
        alt_zero(&req, sizeof(req));
    }
#endif

    rc = mbedtls_gcm_starts(ctx, mode, iv, iv_len);
    if (rc != 0)
        return rc;
    if (add_len > 0u) {
        rc = mbedtls_gcm_update_ad(ctx, add, add_len);
        if (rc != 0)
            return rc;
    }
    if (length > 0u) {
        rc = mbedtls_gcm_update(ctx, input, length, output, length, &olen);
        if (rc != 0)
            return rc;
    }
    return mbedtls_gcm_finish(ctx, NULL, 0u, &olen, tag, tag_len);
}

int
mbedtls_gcm_auth_decrypt(mbedtls_gcm_context *ctx, size_t length,
                         const unsigned char *iv, size_t iv_len,
                         const unsigned char *add, size_t add_len,
                         const unsigned char *tag, size_t tag_len,
                         const unsigned char *input, unsigned char *output)
{
    uint8_t calc[16];
    uint8_t diff = 0u;
    int rc;

    if (!ctx || !tag || tag_len < 4u || tag_len > 16u || !iv || iv_len == 0u)
        return MBEDTLS_ERR_GCM_BAD_INPUT;

#ifdef PANOBSD_DEV_CRYPTO
    dev_crypto_ensure();
    if (g_crypto_fd >= 0 &&
        (g_hw_caps & (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH)) ==
            (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH) &&
        (ctx->aes.key_bits == 128u || ctx->aes.key_bits == 256u) &&
        iv_len <= PANO_CRYPTO_MAX_DATA && add_len <= PANO_CRYPTO_MAX_DATA &&
        length <= PANO_CRYPTO_MAX_DATA) {
        struct pano_crypto_gcm req;
        memset(&req, 0, sizeof(req));
        memcpy(req.key, ctx->aes.key_bytes, ctx->aes.key_bits / 8u);
        req.keybits = ctx->aes.key_bits;
        req.encrypt = 0u;
        req.iv      = iv;
        req.iv_len  = (u_int32_t)iv_len;
        req.aad     = add;
        req.aad_len = (u_int32_t)add_len;
        req.in      = input;
        req.out     = output;
        req.len     = (u_int32_t)length;
        req.tag_len = (u_int32_t)tag_len;
        memcpy(req.tag, tag, tag_len);
        if (ioctl(g_crypto_fd, CRYPTOIO_GCM_CRYPT, &req) == 0) {
            alt_zero(&req, sizeof(req));
            return 0;
        }
        alt_zero(&req, sizeof(req));
        if (output && length > 0u)
            alt_zero(output, length);
        return MBEDTLS_ERR_GCM_AUTH_FAILED;
    }
#endif

    rc = mbedtls_gcm_crypt_and_tag(ctx, MBEDTLS_GCM_DECRYPT, length,
                                   iv, iv_len, add, add_len,
                                   input, output, tag_len, calc);
    if (rc != 0)
        return rc;
    for (size_t i = 0u; i < tag_len; i++)
        diff |= (uint8_t)(tag[i] ^ calc[i]);
    alt_zero(calc, sizeof(calc));
    if (diff != 0u) {
        if (output && length > 0u)
            alt_zero(output, length);
        return MBEDTLS_ERR_GCM_AUTH_FAILED;
    }
    return 0;
}

/* ========================================================================= */
/* ChaCha20 Backend (/dev/crypto HW + RFC 8439 SW Fallback)                  */
/* ========================================================================= */
static uint32_t
rotl32(uint32_t x, int n)
{
    return (x << n) | (x >> (32 - n));
}

static void
sw_cc_qr(uint32_t s[16], int a, int b, int c, int d)
{
    s[a] += s[b]; s[d] ^= s[a]; s[d] = rotl32(s[d], 16);
    s[c] += s[d]; s[b] ^= s[c]; s[b] = rotl32(s[b], 12);
    s[a] += s[b]; s[d] ^= s[a]; s[d] = rotl32(s[d], 8);
    s[c] += s[d]; s[b] ^= s[c]; s[b] = rotl32(s[b], 7);
}

static void
chacha20_gen_block(mbedtls_chacha20_context *ctx)
{
    uint32_t x[16];

    memcpy(x, ctx->state, sizeof(x));
    for (int i = 0; i < 10; i++) {
        sw_cc_qr(x, 0, 4,  8, 12); sw_cc_qr(x, 1, 5,  9, 13);
        sw_cc_qr(x, 2, 6, 10, 14); sw_cc_qr(x, 3, 7, 11, 15);
        sw_cc_qr(x, 0, 5, 10, 15); sw_cc_qr(x, 1, 6, 11, 12);
        sw_cc_qr(x, 2, 7,  8, 13); sw_cc_qr(x, 3, 4,  9, 14);
    }
    for (int i = 0; i < 16; i++)
        alt_put_le32(ctx->keystream8 + (size_t)i * 4u, x[i] + ctx->state[i]);
    ctx->state[12]++;
    ctx->keystream_bytes_used = 0u;
}

void
mbedtls_chacha20_init(mbedtls_chacha20_context *ctx)
{
    if (!ctx)
        return;
    alt_zero(ctx, sizeof(*ctx));
    ctx->keystream_bytes_used = 64u;
}

void
mbedtls_chacha20_free(mbedtls_chacha20_context *ctx)
{
    if (!ctx)
        return;
    alt_zero(ctx, sizeof(*ctx));
}

int
mbedtls_chacha20_setkey(mbedtls_chacha20_context *ctx, const unsigned char key[32])
{
    if (!ctx || !key)
        return MBEDTLS_ERR_CHACHA20_BAD_INPUT_DATA;
    ctx->state[0] = 0x61707865u;
    ctx->state[1] = 0x3320646eu;
    ctx->state[2] = 0x79622d32u;
    ctx->state[3] = 0x6b206574u;
    memcpy(ctx->key_bytes, key, 32u);
    for (uint32_t i = 0u; i < 8u; i++)
        ctx->state[4u + i] = alt_get_le32(key + i * 4u);
    ctx->keystream_bytes_used = 64u;
    return 0;
}

int
mbedtls_chacha20_starts(mbedtls_chacha20_context *ctx,
                        const unsigned char nonce[12], uint32_t counter)
{
    if (!ctx || !nonce)
        return MBEDTLS_ERR_CHACHA20_BAD_INPUT_DATA;
    memcpy(ctx->nonce_bytes, nonce, 12u);
    ctx->state[12]            = counter;
    ctx->state[13]            = alt_get_le32(nonce + 0);
    ctx->state[14]            = alt_get_le32(nonce + 4);
    ctx->state[15]            = alt_get_le32(nonce + 8);
    ctx->keystream_bytes_used = 64u;
    return 0;
}

int
mbedtls_chacha20_update(mbedtls_chacha20_context *ctx, size_t size,
                        const unsigned char *input, unsigned char *output)
{
    size_t i = 0u;

    if (!ctx || (size > 0u && (!input || !output)))
        return MBEDTLS_ERR_CHACHA20_BAD_INPUT_DATA;

    while (i < size && ctx->keystream_bytes_used < 64u) {
        output[i] = (uint8_t)(input[i] ^ ctx->keystream8[ctx->keystream_bytes_used++]);
        i++;
    }

#ifdef PANOBSD_DEV_CRYPTO
    dev_crypto_ensure();
    if (g_crypto_fd >= 0 && (g_hw_caps & PANO_CRYPTO_CAP_CHACHA) != 0u && size - i >= 64u) {
        size_t hw_rem = (size - i) & ~((size_t)63u);
        while (hw_rem > 0u) {
            struct pano_crypto_chacha req;
            size_t chunk = (hw_rem > PANO_CRYPTO_MAX_DATA) ? PANO_CRYPTO_MAX_DATA : hw_rem;
            memcpy(req.key, ctx->key_bytes, 32u);
            memcpy(req.nonce, ctx->nonce_bytes, 12u);
            req.counter = ctx->state[12];
            req.len     = (u_int32_t)chunk;
            req.in      = input + i;
            req.out     = output + i;
            if (ioctl(g_crypto_fd, CRYPTOIO_CHACHA20, &req) < 0)
                break;
            ctx->state[12] += (uint32_t)(chunk / 64u);
            i += chunk;
            hw_rem -= chunk;
            alt_zero(&req, sizeof(req));
        }
    }
#endif

    for (; i < size; i++) {
        if (ctx->keystream_bytes_used >= 64u)
            chacha20_gen_block(ctx);
        output[i] = (uint8_t)(input[i] ^ ctx->keystream8[ctx->keystream_bytes_used++]);
    }
    return 0;
}

int
mbedtls_chacha20_crypt(const unsigned char key[32], const unsigned char nonce[12],
                       uint32_t counter, size_t size,
                       const unsigned char *input, unsigned char *output)
{
    mbedtls_chacha20_context ctx;
    int rc;

    mbedtls_chacha20_init(&ctx);
    rc = mbedtls_chacha20_setkey(&ctx, key);
    if (rc == 0)
        rc = mbedtls_chacha20_starts(&ctx, nonce, counter);
    if (rc == 0)
        rc = mbedtls_chacha20_update(&ctx, size, input, output);
    mbedtls_chacha20_free(&ctx);
    return rc;
}
