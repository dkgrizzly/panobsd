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

#ifndef _RISCV_CRYPTOIO_H_
#define _RISCV_CRYPTOIO_H_

#include <sys/types.h>
#include <sys/ioccom.h>

#define PANO_CRYPTO_CAP_AES      (1u << 0)
#define PANO_CRYPTO_CAP_GHASH    (1u << 1)
#define PANO_CRYPTO_CAP_CHACHA   (1u << 2)
#define PANO_CRYPTO_CAP_AES_DEC  (1u << 3)

#define PANO_CRYPTO_MAX_DATA     (32u * 1024u)
#define PANO_CRYPTO_MAX_RAND     256u

struct pano_crypto_caps {
    u_int32_t id;
    u_int32_t caps;
    u_int32_t ops_aes;
    u_int32_t ops_gcm;
    u_int32_t ops_ghash;
    u_int32_t ops_chacha;
    u_int32_t ops_rand;
};

struct pano_crypto_aes {
    u_int8_t  key[32];
    u_int32_t keybits; /* 128 or 256 */
    u_int32_t enc;     /* 1 = encrypt, 0 = decrypt */
    u_int32_t len;     /* bytes, multiple of 16, <= PANO_CRYPTO_MAX_DATA */
    const void *in;
    void       *out;
};

struct pano_crypto_gcm {
    u_int8_t  key[32];
    u_int32_t keybits; /* 128 or 256 */
    u_int32_t encrypt; /* 1 = encrypt+tag, 0 = auth+decrypt */
    const void *iv;
    u_int32_t iv_len;
    const void *aad;
    u_int32_t aad_len;
    const void *in;
    void       *out;
    u_int32_t len;
    u_int8_t  tag[16];
    u_int32_t tag_len; /* 4..16 */
};

struct pano_crypto_ghash {
    u_int8_t  h[16];
    u_int8_t  y[16];
    const void *data;
    u_int32_t len;     /* bytes, multiple of 16, <= PANO_CRYPTO_MAX_DATA */
};

struct pano_crypto_chacha {
    u_int8_t  key[32];
    u_int8_t  nonce[12];
    u_int32_t counter;
    u_int32_t len;     /* bytes <= PANO_CRYPTO_MAX_DATA */
    const void *in;
    void       *out;
};

struct pano_crypto_rand {
    void     *buf;
    u_int32_t len;     /* bytes <= PANO_CRYPTO_MAX_RAND */
};

#define CRYPTOIO_GET_CAPS   _IOR('C', 0, struct pano_crypto_caps)
#define CRYPTOIO_AES_ECB    _IOWR('C', 1, struct pano_crypto_aes)
#define CRYPTOIO_GCM_CRYPT  _IOWR('C', 2, struct pano_crypto_gcm)
#define CRYPTOIO_GHASH      _IOWR('C', 3, struct pano_crypto_ghash)
#define CRYPTOIO_CHACHA20   _IOWR('C', 4, struct pano_crypto_chacha)
#define CRYPTOIO_RANDOM     _IOWR('C', 5, struct pano_crypto_rand)

#endif /* _RISCV_CRYPTOIO_H_ */
