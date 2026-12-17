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

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/ioctl.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <sys/errno.h>
#include <sys/kernel.h>

#include <machine/machConst.h>
#include <machine/cryptoio.h>

#include "crypto.h"

#define CRYPTO_CHUNK_BYTES 1024u

static int       crypto_probed;
static u_int32_t crypto_id;
static u_int32_t crypto_caps;

static int       crypto_busy;
static int       crypto_want;

static u_int32_t crypto_ops_aes;
static u_int32_t crypto_ops_gcm;
static u_int32_t crypto_ops_ghash;
static u_int32_t crypto_ops_chacha;
static u_int32_t crypto_ops_rand;

static u_int32_t hw_aes_key[8];
static u_int32_t hw_aes_bits;
static u_int32_t hw_aes_enc;
static int       hw_aes_valid;

static u_int8_t  crypto_bounce[CRYPTO_CHUNK_BYTES];
static u_int32_t rand_counter;
static u_int32_t rand_state[4];

static u_int32_t
cr_get_be32(const u_int8_t *p)
{
    return ((u_int32_t)p[0] << 24) | ((u_int32_t)p[1] << 16) |
           ((u_int32_t)p[2] << 8)  | (u_int32_t)p[3];
}

static void
cr_put_be32(u_int8_t *p, u_int32_t v)
{
    p[0] = (u_int8_t)(v >> 24);
    p[1] = (u_int8_t)(v >> 16);
    p[2] = (u_int8_t)(v >> 8);
    p[3] = (u_int8_t)(v & 0xFFu);
}

static u_int32_t
cr_get_le32(const u_int8_t *p)
{
    return (u_int32_t)p[0] | ((u_int32_t)p[1] << 8) |
           ((u_int32_t)p[2] << 16) | ((u_int32_t)p[3] << 24);
}

static void
cr_put_le32(u_int8_t *p, u_int32_t v)
{
    p[0] = (u_int8_t)(v & 0xFFu);
    p[1] = (u_int8_t)(v >> 8);
    p[2] = (u_int8_t)(v >> 16);
    p[3] = (u_int8_t)(v >> 24);
}

static u_int32_t
cr_rdcycle(void)
{
    u_int32_t c;
    __asm__ volatile ("csrr %0, cycle" : "=r"(c));
    return c;
}

static int
crypto_lock(void)
{
    int error;

    while (crypto_busy) {
        crypto_want = 1;
        error = tsleep((caddr_t)&crypto_busy, PZERO | PCATCH, "cryptolk", 0);
        if (error)
            return error;
    }
    crypto_busy = 1;
    return 0;
}

static void
crypto_unlock(void)
{
    crypto_busy = 0;
    if (crypto_want) {
        crypto_want = 0;
        wakeup((caddr_t)&crypto_busy);
    }
}

static void
hw_aes_prepare(const u_int8_t *key, u_int32_t keybits, u_int32_t enc)
{
    u_int32_t kw[8];
    u_int32_t nw = keybits / 32u;
    u_int32_t encf = enc ? PANO_CRYPTO_AES_ENC : 0u;
    u_int32_t k256 = (keybits == 256u) ? PANO_CRYPTO_AES_KEY256 : 0u;
    u_int32_t i;
    int match = hw_aes_valid && (hw_aes_bits == keybits) && (hw_aes_enc == enc);

    for (i = 0u; i < 8u; i++)
        kw[i] = (i < nw) ? cr_get_be32(key + i * 4u) : 0u;
    if (match) {
        for (i = 0u; i < 8u; i++) {
            if (hw_aes_key[i] != kw[i]) {
                match = 0;
                break;
            }
        }
    }
    if (!match) {
        for (i = 0u; i < 8u; i++) {
            PANO_CRYPTO_AES_KEY(i) = kw[i];
            hw_aes_key[i] = kw[i];
        }
        PANO_CRYPTO_AES_CTRL = PANO_CRYPTO_AES_INIT | encf | k256;
        (void)PANO_CRYPTO_AES_STAT;
        while ((PANO_CRYPTO_AES_STAT & PANO_CRYPTO_STAT_READY) == 0u) {}
        hw_aes_bits = keybits;
        hw_aes_enc = enc;
        hw_aes_valid = 1;
    }
}

static void
hw_aes_block(u_int32_t keybits, u_int32_t enc, const u_int8_t in[16], u_int8_t out[16])
{
    u_int32_t encf = enc ? PANO_CRYPTO_AES_ENC : 0u;
    u_int32_t k256 = (keybits == 256u) ? PANO_CRYPTO_AES_KEY256 : 0u;
    u_int32_t i;

    for (i = 0u; i < 4u; i++)
        PANO_CRYPTO_AES_BLK(i) = cr_get_be32(in + i * 4u);
    PANO_CRYPTO_AES_CTRL = PANO_CRYPTO_AES_NEXT | encf | k256;
    (void)PANO_CRYPTO_AES_STAT;
    while ((PANO_CRYPTO_AES_STAT & PANO_CRYPTO_STAT_READY) == 0u) {}
    for (i = 0u; i < 4u; i++)
        cr_put_be32(out + i * 4u, PANO_CRYPTO_AES_RES(i));
}

static void
hw_ghash_load(const u_int32_t h[4], const u_int32_t y[4])
{
    u_int32_t i;

    for (i = 0u; i < 4u; i++) {
        PANO_CRYPTO_GHASH_H(i) = h[i];
        PANO_CRYPTO_GHASH_Y(i) = y[i];
    }
    PANO_CRYPTO_GHASH_CTRL = PANO_CRYPTO_GHASH_LOAD;
}

static void
hw_ghash_step(const u_int8_t blk[16])
{
    u_int32_t i;

    for (i = 0u; i < 4u; i++)
        PANO_CRYPTO_GHASH_X(i) = cr_get_be32(blk + i * 4u);
    PANO_CRYPTO_GHASH_CTRL = PANO_CRYPTO_GHASH_NEXT;
    (void)PANO_CRYPTO_GHASH_STAT;
    while ((PANO_CRYPTO_GHASH_STAT & PANO_CRYPTO_STAT_READY) == 0u) {}
}

static void
hw_ghash_save(u_int32_t y[4])
{
    u_int32_t i;

    for (i = 0u; i < 4u; i++)
        y[i] = PANO_CRYPTO_GHASH_Y(i);
}

static void
gcm_inc32(u_int8_t ctr[16])
{
    u_int32_t v = cr_get_be32(ctr + 12) + 1u;
    cr_put_be32(ctr + 12, v);
}

static void
fill_random_bytes(u_int8_t *out, u_int32_t len)
{
    u_int8_t key[32];
    u_int8_t blk[16];
    u_int8_t res[16];
    u_int32_t off = 0u;
    u_int32_t i;

    rand_state[0] ^= PANO_TIME_US_LO;
    rand_state[1] ^= cr_rdcycle();
    rand_state[2] ^= (u_int32_t)time.tv_sec ^ (u_int32_t)time.tv_usec;
    rand_state[3] ^= ++rand_counter * 0x9e3779b9u;

    if (crypto_caps & PANO_CRYPTO_CAP_AES) {
        for (i = 0u; i < 4u; i++)
            cr_put_be32(key + i * 4u, rand_state[i] ^ 0xA55A5AA5u);
        hw_aes_prepare(key, 128u, 1u);
        while (off < len) {
            u_int32_t take = len - off;
            if (take > 16u)
                take = 16u;
            rand_state[0] += 0x6d2b79f5u;
            rand_state[1] ^= PANO_TIME_US_LO ^ cr_rdcycle();
            for (i = 0u; i < 4u; i++)
                cr_put_be32(blk + i * 4u, rand_state[i]);
            hw_aes_block(128u, 1u, blk, res);
            for (i = 0u; i < 4u; i++)
                rand_state[i] ^= cr_get_be32(res + i * 4u);
            bcopy(res, out + off, take);
            off += take;
        }
        bzero(key, sizeof(key));
        bzero(blk, sizeof(blk));
        bzero(res, sizeof(res));
    } else {
        while (off < len) {
            u_int32_t x = rand_state[0] ^ PANO_TIME_US_LO ^ cr_rdcycle();
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            rand_state[0] = x + (++rand_counter);
            cr_put_le32(res, x);
            for (i = 0u; i < 4u && off < len; i++)
                out[off++] = res[i];
        }
    }
    crypto_ops_rand++;
}

static int
do_aes_ecb(struct pano_crypto_aes *req)
{
    u_int32_t enc = req->enc ? 1u : 0u;
    u_int32_t off = 0u;
    int error;

    if (req->keybits != 128u && req->keybits != 256u)
        return EINVAL;
    if (req->len == 0u || (req->len & 15u) != 0u || req->len > PANO_CRYPTO_MAX_DATA)
        return EINVAL;
    if (req->in == NULL || req->out == NULL)
        return EINVAL;
    if (!(crypto_caps & PANO_CRYPTO_CAP_AES))
        return EOPNOTSUPP;
    if (!enc && !(crypto_caps & PANO_CRYPTO_CAP_AES_DEC))
        return EOPNOTSUPP;

    hw_aes_prepare(req->key, req->keybits, enc);
    while (off < req->len) {
        u_int32_t chunk = req->len - off;
        u_int32_t boff;

        if (chunk > CRYPTO_CHUNK_BYTES)
            chunk = CRYPTO_CHUNK_BYTES;
        error = copyin((const u_int8_t *)req->in + off, crypto_bounce, chunk);
        if (error)
            return error;
        for (boff = 0u; boff < chunk; boff += 16u)
            hw_aes_block(req->keybits, enc, crypto_bounce + boff, crypto_bounce + boff);
        error = copyout(crypto_bounce, (u_int8_t *)req->out + off, chunk);
        if (error)
            return error;
        off += chunk;
    }
    bzero(crypto_bounce, sizeof(crypto_bounce));
    crypto_ops_aes += (req->len >> 4);
    return 0;
}

static int
do_ghash(struct pano_crypto_ghash *req)
{
    u_int32_t h[4], y[4];
    u_int32_t off = 0u;
    u_int32_t i;
    int error;

    if (!(crypto_caps & PANO_CRYPTO_CAP_GHASH))
        return EOPNOTSUPP;
    if ((req->len & 15u) != 0u || req->len > PANO_CRYPTO_MAX_DATA)
        return EINVAL;
    if (req->len > 0u && req->data == NULL)
        return EINVAL;

    for (i = 0u; i < 4u; i++) {
        h[i] = cr_get_be32(req->h + i * 4u);
        y[i] = cr_get_be32(req->y + i * 4u);
    }
    hw_ghash_load(h, y);
    while (off < req->len) {
        u_int32_t chunk = req->len - off;
        u_int32_t boff;

        if (chunk > CRYPTO_CHUNK_BYTES)
            chunk = CRYPTO_CHUNK_BYTES;
        error = copyin((const u_int8_t *)req->data + off, crypto_bounce, chunk);
        if (error)
            return error;
        for (boff = 0u; boff < chunk; boff += 16u)
            hw_ghash_step(crypto_bounce + boff);
        off += chunk;
    }
    hw_ghash_save(y);
    for (i = 0u; i < 4u; i++)
        cr_put_be32(req->y + i * 4u, y[i]);
    bzero(crypto_bounce, sizeof(crypto_bounce));
    crypto_ops_ghash += (req->len >> 4);
    return 0;
}

static int
do_gcm_crypt(struct pano_crypto_gcm *req)
{
    u_int8_t hbytes[16], zero16[16], j0[16], ctr[16], s0[16], blk[16], ks[16], calc[16];
    u_int32_t h[4], y[4] = {0u, 0u, 0u, 0u};
    u_int32_t off, i;
    u_int8_t diff;
    int error;

    if ((crypto_caps & (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH)) !=
        (PANO_CRYPTO_CAP_AES | PANO_CRYPTO_CAP_GHASH))
        return EOPNOTSUPP;
    if (req->keybits != 128u && req->keybits != 256u)
        return EINVAL;
    if (req->iv == NULL || req->iv_len == 0u || req->iv_len > PANO_CRYPTO_MAX_DATA)
        return EINVAL;
    if (req->aad_len > PANO_CRYPTO_MAX_DATA || req->len > PANO_CRYPTO_MAX_DATA)
        return EINVAL;
    if (req->aad_len > 0u && req->aad == NULL)
        return EINVAL;
    if (req->len > 0u && (req->in == NULL || req->out == NULL))
        return EINVAL;
    if (req->tag_len < 4u || req->tag_len > 16u)
        return EINVAL;

    hw_aes_prepare(req->key, req->keybits, 1u);
    bzero(zero16, sizeof(zero16));
    hw_aes_block(req->keybits, 1u, zero16, hbytes);
    for (i = 0u; i < 4u; i++)
        h[i] = cr_get_be32(hbytes + i * 4u);

    if (req->iv_len == 12u) {
        error = copyin(req->iv, j0, 12u);
        if (error)
            return error;
        j0[12] = 0u; j0[13] = 0u; j0[14] = 0u; j0[15] = 1u;
    } else {
        u_int32_t yzero[4] = {0u, 0u, 0u, 0u};
        hw_ghash_load(h, yzero);
        off = 0u;
        while (off < req->iv_len) {
            u_int32_t chunk = req->iv_len - off;
            u_int32_t boff = 0u;
            if (chunk > CRYPTO_CHUNK_BYTES)
                chunk = CRYPTO_CHUNK_BYTES;
            error = copyin((const u_int8_t *)req->iv + off, crypto_bounce, chunk);
            if (error)
                return error;
            while (boff < chunk) {
                u_int32_t take = chunk - boff;
                if (take >= 16u) {
                    hw_ghash_step(crypto_bounce + boff);
                    boff += 16u;
                } else {
                    bzero(blk, 16u);
                    bcopy(crypto_bounce + boff, blk, take);
                    hw_ghash_step(blk);
                    boff += take;
                }
            }
            off += chunk;
        }
        bzero(blk, 16u);
        cr_put_be32(blk + 8, (u_int32_t)((req->iv_len >> 29) & 0xFFFFFFFFu));
        cr_put_be32(blk + 12, (u_int32_t)(req->iv_len << 3));
        hw_ghash_step(blk);
        hw_ghash_save(y);
        for (i = 0u; i < 4u; i++) {
            cr_put_be32(j0 + i * 4u, y[i]);
            y[i] = 0u;
        }
    }

    bcopy(j0, ctr, 16u);
    gcm_inc32(ctr);

    /* Reset GHASH accumulator and process AAD */
    hw_ghash_load(h, y);
    off = 0u;
    while (off < req->aad_len) {
        u_int32_t chunk = req->aad_len - off;
        u_int32_t boff = 0u;
        if (chunk > CRYPTO_CHUNK_BYTES)
            chunk = CRYPTO_CHUNK_BYTES;
        error = copyin((const u_int8_t *)req->aad + off, crypto_bounce, chunk);
        if (error)
            return error;
        while (boff < chunk) {
            u_int32_t take = chunk - boff;
            if (take >= 16u) {
                hw_ghash_step(crypto_bounce + boff);
                boff += 16u;
            } else {
                bzero(blk, 16u);
                bcopy(crypto_bounce + boff, blk, take);
                hw_ghash_step(blk);
                boff += take;
            }
        }
        off += chunk;
    }

    /* Payload CTR encryption/decryption + GHASH */
    off = 0u;
    while (off < req->len) {
        u_int32_t chunk = req->len - off;
        u_int32_t boff = 0u;
        if (chunk > CRYPTO_CHUNK_BYTES)
            chunk = CRYPTO_CHUNK_BYTES;
        error = copyin((const u_int8_t *)req->in + off, crypto_bounce, chunk);
        if (error)
            return error;
        while (boff < chunk) {
            u_int32_t take = chunk - boff;
            u_int32_t k;
            if (take > 16u)
                take = 16u;
            hw_aes_block(req->keybits, 1u, ctr, ks);
            gcm_inc32(ctr);
            bzero(blk, 16u);
            for (k = 0u; k < take; k++) {
                u_int8_t pt_or_ct = crypto_bounce[boff + k];
                u_int8_t out_b = pt_or_ct ^ ks[k];
                crypto_bounce[boff + k] = out_b;
                blk[k] = req->encrypt ? out_b : pt_or_ct;
            }
            hw_ghash_step(blk);
            boff += take;
        }
        error = copyout(crypto_bounce, (u_int8_t *)req->out + off, chunk);
        if (error)
            return error;
        off += chunk;
    }

    /* Final length block and tag computation */
    bzero(blk, 16u);
    cr_put_be32(blk + 0, (u_int32_t)((req->aad_len >> 29) & 0xFFFFFFFFu));
    cr_put_be32(blk + 4, (u_int32_t)(req->aad_len << 3));
    cr_put_be32(blk + 8, (u_int32_t)((req->len >> 29) & 0xFFFFFFFFu));
    cr_put_be32(blk + 12, (u_int32_t)(req->len << 3));
    hw_ghash_step(blk);
    hw_ghash_save(y);

    hw_aes_block(req->keybits, 1u, j0, s0);
    for (i = 0u; i < req->tag_len; i++) {
        u_int8_t yb = (u_int8_t)(y[i >> 2] >> (24u - 8u * (i & 3u)));
        calc[i] = yb ^ s0[i];
    }

    bzero(hbytes, sizeof(hbytes));
    bzero(s0, sizeof(s0));
    bzero(ks, sizeof(ks));
    bzero(crypto_bounce, sizeof(crypto_bounce));
    crypto_ops_gcm++;

    if (req->encrypt) {
        bcopy(calc, req->tag, req->tag_len);
        return 0;
    }

    diff = 0u;
    for (i = 0u; i < req->tag_len; i++)
        diff |= (u_int8_t)(req->tag[i] ^ calc[i]);
    bzero(calc, sizeof(calc));
    if (diff != 0u) {
        /* Wipe plaintext buffer on authentication failure */
        off = 0u;
        while (off < req->len) {
            u_int32_t chunk = req->len - off;
            if (chunk > CRYPTO_CHUNK_BYTES)
                chunk = CRYPTO_CHUNK_BYTES;
            (void)copyout(crypto_bounce, (u_int8_t *)req->out + off, chunk);
            off += chunk;
        }
        return EINVAL;
    }
    return 0;
}

static int
do_chacha20(struct pano_crypto_chacha *req)
{
    u_int8_t ks[64];
    u_int32_t off = 0u;
    u_int32_t i;
    int started = 0;
    int error;

    if (!(crypto_caps & PANO_CRYPTO_CAP_CHACHA))
        return EOPNOTSUPP;
    if (req->len > PANO_CRYPTO_MAX_DATA)
        return EINVAL;
    if (req->len > 0u && (req->in == NULL || req->out == NULL))
        return EINVAL;

    for (i = 0u; i < 8u; i++)
        PANO_CRYPTO_CC_KEY(i) = cr_get_le32(req->key + i * 4u);
    for (i = 0u; i < 3u; i++)
        PANO_CRYPTO_CC_IV(i) = cr_get_le32(req->nonce + i * 4u);
    PANO_CRYPTO_CC_CTR = req->counter;

    while (off < req->len) {
        u_int32_t chunk = req->len - off;
        u_int32_t boff = 0u;

        if (chunk > CRYPTO_CHUNK_BYTES)
            chunk = CRYPTO_CHUNK_BYTES;
        error = copyin((const u_int8_t *)req->in + off, crypto_bounce, chunk);
        if (error)
            return error;
        while (boff < chunk) {
            u_int32_t take = chunk - boff;
            u_int32_t k;
            if (take > 64u)
                take = 64u;
            if (!started) {
                PANO_CRYPTO_CC_CTRL = PANO_CRYPTO_CC_ROUNDS(20u) | PANO_CRYPTO_CC_INIT;
                started = 1;
            } else {
                PANO_CRYPTO_CC_CTRL = PANO_CRYPTO_CC_ROUNDS(20u) | PANO_CRYPTO_CC_NEXT;
            }
            (void)PANO_CRYPTO_CC_STAT;
            while ((PANO_CRYPTO_CC_STAT & PANO_CRYPTO_STAT_READY) == 0u) {}
            for (i = 0u; i < 16u; i++)
                cr_put_le32(ks + i * 4u, PANO_CRYPTO_CC_OUT(i));
            for (k = 0u; k < take; k++)
                crypto_bounce[boff + k] ^= ks[k];
            boff += take;
            crypto_ops_chacha++;
        }
        error = copyout(crypto_bounce, (u_int8_t *)req->out + off, chunk);
        if (error)
            return error;
        off += chunk;
    }
    bzero(ks, sizeof(ks));
    bzero(crypto_bounce, sizeof(crypto_bounce));
    return 0;
}

void
crypto_pano_attach(int unit)
{
    if (unit != 0 || crypto_probed)
        return;
    crypto_probed = 1;
    crypto_id = PANO_CRYPTO_ID;
    if (crypto_id == PANO_CRYPTO_ID_MAGIC) {
        crypto_caps = PANO_CRYPTO_CAP;
        printf("crypto0 at 0x%x (PTCR caps=0x%x)\n", PANO_CRYPTO_BASE, crypto_caps);
    } else {
        crypto_caps = 0u;
        printf("crypto0: absent (id=0x%x)\n", crypto_id);
    }
}

int
cryptoopen(dev_t dev, int flags, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    if (!crypto_probed)
        crypto_pano_attach(0);
    return 0;
}

int
cryptoclose(dev_t dev, int flags, int mode, struct proc *p)
{
    return 0;
}

int
cryptoread(dev_t dev, struct uio *uio, int flag)
{
    u_int8_t buf[128];
    int error;

    if (minor(dev) != 0)
        return ENXIO;
    while (uio->uio_resid > 0) {
        u_int32_t take = (uio->uio_resid > sizeof(buf)) ? (u_int32_t)sizeof(buf) : (u_int32_t)uio->uio_resid;
        error = crypto_lock();
        if (error)
            return error;
        fill_random_bytes(buf, take);
        crypto_unlock();
        error = uiomove((caddr_t)buf, (int)take, uio);
        bzero(buf, sizeof(buf));
        if (error)
            return error;
    }
    return 0;
}

int
cryptowrite(dev_t dev, struct uio *uio, int flag)
{
    return ENODEV;
}

int
cryptoioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    int error;

    if (minor(dev) != 0)
        return ENXIO;

    switch (cmd) {
    case CRYPTOIO_GET_CAPS: {
        struct pano_crypto_caps *cp = (struct pano_crypto_caps *)data;
        cp->id = crypto_id;
        cp->caps = crypto_caps;
        cp->ops_aes = crypto_ops_aes;
        cp->ops_gcm = crypto_ops_gcm;
        cp->ops_ghash = crypto_ops_ghash;
        cp->ops_chacha = crypto_ops_chacha;
        cp->ops_rand = crypto_ops_rand;
        return 0;
    }
    case CRYPTOIO_AES_ECB:
        error = crypto_lock();
        if (error)
            return error;
        error = do_aes_ecb((struct pano_crypto_aes *)data);
        crypto_unlock();
        return error;

    case CRYPTOIO_GCM_CRYPT:
        error = crypto_lock();
        if (error)
            return error;
        error = do_gcm_crypt((struct pano_crypto_gcm *)data);
        crypto_unlock();
        return error;

    case CRYPTOIO_GHASH:
        error = crypto_lock();
        if (error)
            return error;
        error = do_ghash((struct pano_crypto_ghash *)data);
        crypto_unlock();
        return error;

    case CRYPTOIO_CHACHA20:
        error = crypto_lock();
        if (error)
            return error;
        error = do_chacha20((struct pano_crypto_chacha *)data);
        crypto_unlock();
        return error;

    case CRYPTOIO_RANDOM: {
        struct pano_crypto_rand *rp = (struct pano_crypto_rand *)data;
        u_int8_t rbuf[PANO_CRYPTO_MAX_RAND];
        if (rp->len == 0u)
            return 0;
        if (rp->len > PANO_CRYPTO_MAX_RAND || rp->buf == NULL)
            return EINVAL;
        error = crypto_lock();
        if (error)
            return error;
        fill_random_bytes(rbuf, rp->len);
        crypto_unlock();
        error = copyout(rbuf, rp->buf, rp->len);
        bzero(rbuf, sizeof(rbuf));
        return error;
    }
    default:
        return ENOTTY;
    }
}
