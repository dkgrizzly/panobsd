/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PANOBSD_CHACHA20_ALT_H
#define PANOBSD_CHACHA20_ALT_H

#include <stddef.h>
#include <stdint.h>

typedef struct mbedtls_chacha20_context {
    uint32_t state[16];
    uint8_t  key_bytes[32];
    uint8_t  nonce_bytes[12];
    uint8_t  keystream8[64];
    size_t   keystream_bytes_used;
} mbedtls_chacha20_context;

#endif /* PANOBSD_CHACHA20_ALT_H */
