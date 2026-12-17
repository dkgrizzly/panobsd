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

#include <sys/types.h>
#include <sys/ioctl.h>
#include <cryptoio.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int
fail_msg(const char *msg)
{
    printf("cryptotest: FAIL %s (errno=%d)\n", msg, errno);
    return 1;
}

static int
test_aes_ecb(int fd, u_int32_t caps)
{
    static const u_int8_t key256[32] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
    };
    static const u_int8_t pt[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
    };
    static const u_int8_t exp128[16] = {
        0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
        0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a
    };
    static const u_int8_t exp256[16] = {
        0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
        0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89
    };
    struct pano_crypto_aes req;
    u_int8_t buf[16], dec[16];

    memset(&req, 0, sizeof(req));
    memcpy(req.key, key256, 16);
    req.keybits = 128;
    req.enc = 1;
    req.len = sizeof(pt);
    req.in = pt;
    req.out = buf;
    if (ioctl(fd, CRYPTOIO_AES_ECB, &req) < 0)
        return fail_msg("AES-128 ECB encrypt ioctl");
    if (memcmp(buf, exp128, 16) != 0)
        return fail_msg("AES-128 ECB encrypt mismatch");

    if (caps & PANO_CRYPTO_CAP_AES_DEC) {
        req.enc = 0;
        req.in = buf;
        req.out = dec;
        if (ioctl(fd, CRYPTOIO_AES_ECB, &req) < 0)
            return fail_msg("AES-128 ECB decrypt ioctl");
        if (memcmp(dec, pt, 16) != 0)
            return fail_msg("AES-128 ECB decrypt mismatch");
    }

    memset(&req, 0, sizeof(req));
    memcpy(req.key, key256, 32);
    req.keybits = 256;
    req.enc = 1;
    req.len = sizeof(pt);
    req.in = pt;
    req.out = buf;
    if (ioctl(fd, CRYPTOIO_AES_ECB, &req) < 0)
        return fail_msg("AES-256 ECB encrypt ioctl");
    if (memcmp(buf, exp256, 16) != 0)
        return fail_msg("AES-256 ECB encrypt mismatch");

    if (caps & PANO_CRYPTO_CAP_AES_DEC) {
        req.enc = 0;
        req.in = buf;
        req.out = dec;
        if (ioctl(fd, CRYPTOIO_AES_ECB, &req) < 0)
            return fail_msg("AES-256 ECB decrypt ioctl");
        if (memcmp(dec, pt, 16) != 0)
            return fail_msg("AES-256 ECB decrypt mismatch");
    }

    return 0;
}

static int
test_gcm(int fd)
{
    static const u_int8_t key256[32] = {
        0xfe, 0xff, 0xe9, 0x92, 0x86, 0x65, 0x73, 0x1c,
        0x6d, 0x6a, 0x8f, 0x94, 0x67, 0x30, 0x83, 0x08,
        0xfe, 0xff, 0xe9, 0x92, 0x86, 0x65, 0x73, 0x1c,
        0x6d, 0x6a, 0x8f, 0x94, 0x67, 0x30, 0x83, 0x08
    };
    static const u_int8_t iv[12] = {
        0xca, 0xfe, 0xba, 0xbe, 0xfa, 0xce, 0xdb, 0xad,
        0xde, 0xca, 0xf8, 0x88
    };
    static const u_int8_t aad[20] = {
        0xfe, 0xed, 0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef,
        0xfe, 0xed, 0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef,
        0xab, 0xad, 0xda, 0xd2
    };
    static const u_int8_t pt[60] = {
        0xd9, 0x31, 0x32, 0x25, 0xf8, 0x84, 0x06, 0xe5,
        0xa5, 0x59, 0x09, 0xc5, 0xaf, 0xf5, 0x26, 0x9a,
        0x86, 0xa7, 0xa9, 0x53, 0x15, 0x34, 0xf7, 0xda,
        0x2e, 0x4c, 0x30, 0x3d, 0x8a, 0x31, 0x8a, 0x72,
        0x1c, 0x3c, 0x0c, 0x95, 0x95, 0x68, 0x09, 0x53,
        0x2f, 0xcf, 0x0e, 0x24, 0x49, 0xa6, 0xb5, 0x25,
        0xb1, 0x6a, 0xed, 0xf5, 0xaa, 0x0d, 0xe6, 0x57,
        0xba, 0x63, 0x7b, 0x39
    };
    static const u_int8_t exp_ct128[60] = {
        0x42, 0x83, 0x1e, 0xc2, 0x21, 0x77, 0x74, 0x24,
        0x4b, 0x72, 0x21, 0xb7, 0x84, 0xd0, 0xd4, 0x9c,
        0xe3, 0xaa, 0x21, 0x2f, 0x2c, 0x02, 0xa4, 0xe0,
        0x35, 0xc1, 0x7e, 0x23, 0x29, 0xac, 0xa1, 0x2e,
        0x21, 0xd5, 0x14, 0xb2, 0x54, 0x66, 0x93, 0x1c,
        0x7d, 0x8f, 0x6a, 0x5a, 0xac, 0x84, 0xaa, 0x05,
        0x1b, 0xa3, 0x0b, 0x39, 0x6a, 0x0a, 0xac, 0x97,
        0x3d, 0x58, 0xe0, 0x91
    };
    static const u_int8_t exp_tag128[16] = {
        0x5b, 0xc9, 0x4f, 0xbc, 0x32, 0x21, 0xa5, 0xdb,
        0x94, 0xfa, 0xe9, 0x5a, 0xe7, 0x12, 0x1a, 0x47
    };
    static const u_int8_t exp_ct256[60] = {
        0x52, 0x2d, 0xc1, 0xf0, 0x99, 0x56, 0x7d, 0x07,
        0xf4, 0x7f, 0x37, 0xa3, 0x2a, 0x84, 0x42, 0x7d,
        0x64, 0x3a, 0x8c, 0xdc, 0xbf, 0xe5, 0xc0, 0xc9,
        0x75, 0x98, 0xa2, 0xbd, 0x25, 0x55, 0xd1, 0xaa,
        0x8c, 0xb0, 0x8e, 0x48, 0x59, 0x0d, 0xbb, 0x3d,
        0xa7, 0xb0, 0x8b, 0x10, 0x56, 0x82, 0x88, 0x38,
        0xc5, 0xf6, 0x1e, 0x63, 0x93, 0xba, 0x7a, 0x0a,
        0xbc, 0xc9, 0xf6, 0x62
    };
    static const u_int8_t exp_tag256[16] = {
        0x76, 0xfc, 0x6e, 0xce, 0x0f, 0x4e, 0x17, 0x68,
        0xcd, 0xdf, 0x88, 0x53, 0xbb, 0x2d, 0x55, 0x1b
    };
    struct pano_crypto_gcm req;
    u_int8_t ct[60], dec[60];
    int bits, k;

    for (k = 0; k < 2; k++) {
        const u_int8_t *exp_ct = (k == 0) ? exp_ct128 : exp_ct256;
        const u_int8_t *exp_tag = (k == 0) ? exp_tag128 : exp_tag256;
        bits = (k == 0) ? 128 : 256;

        memset(&req, 0, sizeof(req));
        memcpy(req.key, key256, (size_t)(bits / 8));
        req.keybits = (u_int32_t)bits;
        req.encrypt = 1;
        req.iv = iv;
        req.iv_len = sizeof(iv);
        req.aad = aad;
        req.aad_len = sizeof(aad);
        req.in = pt;
        req.out = ct;
        req.len = sizeof(pt);
        req.tag_len = 16;

        if (ioctl(fd, CRYPTOIO_GCM_CRYPT, &req) < 0)
            return fail_msg(k == 0 ? "GCM-128 enc ioctl" : "GCM-256 enc ioctl");
        if (memcmp(ct, exp_ct, sizeof(pt)) != 0)
            return fail_msg(k == 0 ? "GCM-128 enc ct" : "GCM-256 enc ct");
        if (memcmp(req.tag, exp_tag, 16) != 0)
            return fail_msg(k == 0 ? "GCM-128 enc tag" : "GCM-256 enc tag");

        memset(dec, 0, sizeof(dec));
        req.encrypt = 0;
        req.in = ct;
        req.out = dec;
        if (ioctl(fd, CRYPTOIO_GCM_CRYPT, &req) < 0)
            return fail_msg(k == 0 ? "GCM-128 dec ioctl" : "GCM-256 dec ioctl");
        if (memcmp(dec, pt, sizeof(pt)) != 0)
            return fail_msg(k == 0 ? "GCM-128 dec pt" : "GCM-256 dec pt");

        /* Tamper rejection */
        req.tag[0] ^= 0x01;
        if (ioctl(fd, CRYPTOIO_GCM_CRYPT, &req) == 0 || errno != EINVAL)
            return fail_msg(k == 0 ? "GCM-128 tamper reject" : "GCM-256 tamper reject");
    }

    return 0;
}

static int
test_chacha20(int fd)
{
    static const u_int8_t key[32] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
    };
    static const u_int8_t nonce[12] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4a,
        0x00, 0x00, 0x00, 0x00
    };
    static const char pt[114] =
        "Ladies and Gentlemen of the class of '99: "
        "If I could offer you only one tip for the future, sunscreen would be it.";
    static const u_int8_t exp_ct[114] = {
        0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80,
        0x41, 0xba, 0x07, 0x28, 0xdd, 0x0d, 0x69, 0x81,
        0xe9, 0x7e, 0x7a, 0xec, 0x1d, 0x43, 0x60, 0xc2,
        0x0a, 0x27, 0xaf, 0xcc, 0xfd, 0x9f, 0xae, 0x0b,
        0xf9, 0x1b, 0x65, 0xc5, 0x52, 0x47, 0x33, 0xab,
        0x8f, 0x59, 0x3d, 0xab, 0xcd, 0x62, 0xb3, 0x57,
        0x16, 0x39, 0xd6, 0x24, 0xe6, 0x51, 0x52, 0xab,
        0x8f, 0x53, 0x0c, 0x35, 0x9f, 0x08, 0x61, 0xd8,
        0x07, 0xca, 0x0d, 0xbf, 0x50, 0x0d, 0x6a, 0x61,
        0x56, 0xa3, 0x8e, 0x08, 0x8a, 0x22, 0xb6, 0x5e,
        0x52, 0xbc, 0x51, 0x4d, 0x16, 0xcc, 0xf8, 0x06,
        0x81, 0x8c, 0xe9, 0x1a, 0xb7, 0x79, 0x37, 0x36,
        0x5a, 0xf9, 0x0b, 0xbf, 0x74, 0xa3, 0x5b, 0xe6,
        0xb4, 0x0b, 0x8e, 0xed, 0xf2, 0x78, 0x5e, 0x42,
        0x87, 0x4d
    };
    struct pano_crypto_chacha req;
    u_int8_t out[114];

    memset(&req, 0, sizeof(req));
    memcpy(req.key, key, sizeof(key));
    memcpy(req.nonce, nonce, sizeof(nonce));
    req.counter = 1;
    req.len = sizeof(pt);
    req.in = pt;
    req.out = out;

    if (ioctl(fd, CRYPTOIO_CHACHA20, &req) < 0)
        return fail_msg("ChaCha20 ioctl");
    if (memcmp(out, exp_ct, sizeof(exp_ct)) != 0)
        return fail_msg("ChaCha20 output mismatch");

    return 0;
}

static int
test_random(int fd)
{
    struct pano_crypto_rand req;
    u_int8_t b1[64], b2[64];
    int i, nonzero = 0;

    memset(b1, 0, sizeof(b1));
    memset(b2, 0, sizeof(b2));

    req.buf = b1;
    req.len = sizeof(b1);
    if (ioctl(fd, CRYPTOIO_RANDOM, &req) < 0)
        return fail_msg("RANDOM ioctl 1");

    req.buf = b2;
    req.len = sizeof(b2);
    if (ioctl(fd, CRYPTOIO_RANDOM, &req) < 0)
        return fail_msg("RANDOM ioctl 2");

    for (i = 0; i < (int)sizeof(b1); i++) {
        if (b1[i] != 0) {
            nonzero = 1;
            break;
        }
    }
    if (!nonzero)
        return fail_msg("RANDOM all zeros");
    if (memcmp(b1, b2, sizeof(b1)) == 0)
        return fail_msg("RANDOM duplicate output");

    return 0;
}

int
main(void)
{
    struct pano_crypto_caps caps;
    int fd;

    fd = open("/dev/crypto", O_RDWR, 0);
    if (fd < 0)
        return fail_msg("open /dev/crypto");

    memset(&caps, 0, sizeof(caps));
    if (ioctl(fd, CRYPTOIO_GET_CAPS, &caps) < 0) {
        close(fd);
        return fail_msg("CRYPTOIO_GET_CAPS");
    }
    printf("cryptotest: id=0x%08lx caps=0x%lx\n",
           (unsigned long)caps.id, (unsigned long)caps.caps);

    if (caps.id != 0x50544352u || (caps.caps & PANO_CRYPTO_CAP_AES) == 0) {
        close(fd);
        return fail_msg("bad crypto caps");
    }

    if (test_aes_ecb(fd, caps.caps) != 0 ||
        test_gcm(fd) != 0 ||
        ((caps.caps & PANO_CRYPTO_CAP_CHACHA) && test_chacha20(fd) != 0) ||
        test_random(fd) != 0) {
        close(fd);
        return 1;
    }

    if (ioctl(fd, CRYPTOIO_GET_CAPS, &caps) < 0) {
        close(fd);
        return fail_msg("CRYPTOIO_GET_CAPS final");
    }
    close(fd);

    if (caps.ops_aes == 0 || caps.ops_gcm == 0 ||
        ((caps.caps & PANO_CRYPTO_CAP_CHACHA) && caps.ops_chacha == 0))
        return fail_msg("ops counters not incremented");

    printf("cryptotest: ops_aes=%lu ops_gcm=%lu ops_chacha=%lu\n",
           (unsigned long)caps.ops_aes,
           (unsigned long)caps.ops_gcm,
           (unsigned long)caps.ops_chacha);
    printf("M9_CRYPTO_PASS\n");
    return 0;
}
