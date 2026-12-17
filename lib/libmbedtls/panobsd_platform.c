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
#include <sys/time.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

#include "mbedtls/platform_time.h"
#include "mbedtls/sha256.h"
#include "psa/crypto.h"

#ifdef PANOBSD_DEV_CRYPTO
#include <sys/ioctl.h>
#include <machine/cryptoio.h>
#endif

mbedtls_ms_time_t
mbedtls_ms_time(void)
{
    struct timeval tv;

    if (gettimeofday(&tv, NULL) != 0)
        return (mbedtls_ms_time_t)time(NULL) * 1000;
    return (mbedtls_ms_time_t)tv.tv_sec * 1000 + (mbedtls_ms_time_t)(tv.tv_usec / 1000);
}

psa_status_t
mbedtls_psa_external_get_random(mbedtls_psa_external_random_context_t *context,
                                uint8_t *output, size_t output_size,
                                size_t *output_length)
{
    static uint32_t ctr = 0x13572468u;
    size_t off = 0u;
    (void)context;

    if (!output_length || (output_size > 0u && !output))
        return PSA_ERROR_INVALID_ARGUMENT;

#ifdef PANOBSD_DEV_CRYPTO
    {
        int fd = open("/dev/crypto", O_RDONLY);
        if (fd >= 0) {
            int ok = 1;
            while (off < output_size) {
                struct pano_crypto_rand req;
                size_t chunk = output_size - off;
                if (chunk > PANO_CRYPTO_MAX_RAND)
                    chunk = PANO_CRYPTO_MAX_RAND;
                req.buf = output + off;
                req.len = (u_int32_t)chunk;
                if (ioctl(fd, CRYPTOIO_RANDOM, &req) < 0) {
                    ok = 0;
                    break;
                }
                off += chunk;
            }
            close(fd);
            if (ok) {
                *output_length = output_size;
                return PSA_SUCCESS;
            }
            off = 0u;
        }
    }
#else
    {
        int fd = open("/dev/urandom", O_RDONLY);
        if (fd >= 0) {
            while (off < output_size) {
                ssize_t n = read(fd, output + off, output_size - off);
                if (n <= 0)
                    break;
                off += (size_t)n;
            }
            close(fd);
            if (off == output_size) {
                *output_length = output_size;
                return PSA_SUCCESS;
            }
            off = 0u;
        }
    }
#endif

    while (off < output_size) {
        struct timeval tv;
        uint32_t seed[4];
        uint8_t digest[32];
        size_t take = output_size - off;

        (void)gettimeofday(&tv, NULL);
        seed[0] = (uint32_t)tv.tv_sec;
        seed[1] = (uint32_t)tv.tv_usec;
        seed[2] = (uint32_t)getpid();
        seed[3] = ++ctr;
        if (mbedtls_sha256((const uint8_t *)seed, sizeof(seed), digest, 0) != 0)
            return PSA_ERROR_HARDWARE_FAILURE;
        if (take > sizeof(digest))
            take = sizeof(digest);
        memcpy(output + off, digest, take);
        off += take;
    }
    *output_length = output_size;
    return PSA_SUCCESS;
}
