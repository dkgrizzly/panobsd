// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Host sanitizer test (ASan + UBSan + LSan) for PanoBSD Milestone 9:
 * - Mbed TLS 3.6.3 ALT SW fallback (AES ECB, AES-GCM, ChaCha20, PSA RNG)
 * - OpenSSL BN_* shim (stack BN_init & heap BN_new/BN_dup, arithmetic, BN_exp, BN_bn2dec)
 * - OpenSSL SSL and X509 shims: live TLS loopback handshake + SAN and CN inspection
 */

#define _POSIX_C_SOURCE 200809L
#define MBEDTLS_ALLOW_PRIVATE_ACCESS

#include <sys/types.h>
#include <sys/socket.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mbedtls/aes.h"
#include "mbedtls/chacha20.h"
#include "mbedtls/gcm.h"
#include "mbedtls/pk.h"
#include "mbedtls/psa_util.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#include "openssl/bn.h"
#include "openssl/err.h"
#include "openssl/ssl.h"

#define CHECK(cond) do {                                                \
    if (!(cond)) {                                                      \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1);                                                        \
    }                                                                   \
} while (0)

/* Self-signed P-256 test cert: CN=localhost, SAN=DNS:localhost,DNS:test.panobsd.local,IP:192.0.2.1 */
static const char TEST_CERT_PEM[] =
"-----BEGIN CERTIFICATE-----\n"
"MIIBsTCCAVegAwIBAgIUZgSRzaRCCjE7ElJn8W6416wrSO8wCgYIKoZIzj0EAwIw\n"
"FDESMBAGA1UEAwwJbG9jYWxob3N0MCAXDTI2MTIxNzIyMjM0OFoYDzIxMDAxMTE5\n"
"MjIyMzQ4WjAUMRIwEAYDVQQDDAlsb2NhbGhvc3QwWTATBgcqhkjOPQIBBggqhkjO\n"
"PQMBBwNCAATBat02Lz9s4YWJHU55fMaPVevPzW/uRffrLX9nr7B7DKcKJQUazfAX\n"
"OSvHt4LmRXXJmMXgnQLYBm15P2Bx+LLNo4GEMIGBMB0GA1UdDgQWBBTk/MD+jHq6\n"
"pM+8be+soKFf2aCkqDAfBgNVHSMEGDAWgBTk/MD+jHq6pM+8be+soKFf2aCkqDAP\n"
"BgNVHRMBAf8EBTADAQH/MC4GA1UdEQQnMCWCCWxvY2FsaG9zdIISdGVzdC5wYW5v\n"
"YnNkLmxvY2FshwTAAAIBMAoGCCqGSM49BAMCA0gAMEUCIBJRMYkuP8VTHGrO07yY\n"
"YokhZfLOArNc+2V2CteqnKG2AiEA0Ms5PQP4N6qm3Qxo5AmWRrIgT0Q+SrMalcfj\n"
"QmAgpZU=\n"
"-----END CERTIFICATE-----\n";

static const char TEST_KEY_PEM[] =
"-----BEGIN PRIVATE KEY-----\n"
"MIGHAgEAMBMGByqGSM49AgEGCCqGSM49AwEHBG0wawIBAQQgHxnnbRDRgGqTNfYb\n"
"//JB7rcZ4Z5JlsrBgL3+XKOkpF2hRANCAATBat02Lz9s4YWJHU55fMaPVevPzW/u\n"
"RffrLX9nr7B7DKcKJQUazfAXOSvHt4LmRXXJmMXgnQLYBm15P2Bx+LLN\n"
"-----END PRIVATE KEY-----\n";

static void
test_mbedtls_sw_vectors(void)
{
    static const uint8_t key256[32] = {
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f,
        0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17,
        0x18, 0x19, 0x1a, 0x1b, 0x1c, 0x1d, 0x1e, 0x1f
    };
    static const uint8_t pt_ecb[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
    };
    static const uint8_t exp_ecb128[16] = {
        0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30,
        0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a
    };
    static const uint8_t exp_ecb256[16] = {
        0x8e, 0xa2, 0xb7, 0xca, 0x51, 0x67, 0x45, 0xbf,
        0xea, 0xfc, 0x49, 0x90, 0x4b, 0x49, 0x60, 0x89
    };
    static const uint8_t gcm_key[32] = {
        0xfe, 0xff, 0xe9, 0x92, 0x86, 0x65, 0x73, 0x1c,
        0x6d, 0x6a, 0x8f, 0x94, 0x67, 0x30, 0x83, 0x08,
        0xfe, 0xff, 0xe9, 0x92, 0x86, 0x65, 0x73, 0x1c,
        0x6d, 0x6a, 0x8f, 0x94, 0x67, 0x30, 0x83, 0x08
    };
    static const uint8_t gcm_iv[12] = {
        0xca, 0xfe, 0xba, 0xbe, 0xfa, 0xce, 0xdb, 0xad,
        0xde, 0xca, 0xf8, 0x88
    };
    static const uint8_t gcm_aad[20] = {
        0xfe, 0xed, 0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef,
        0xfe, 0xed, 0xfa, 0xce, 0xde, 0xad, 0xbe, 0xef,
        0xab, 0xad, 0xda, 0xd2
    };
    static const uint8_t gcm_pt[60] = {
        0xd9, 0x31, 0x32, 0x25, 0xf8, 0x84, 0x06, 0xe5,
        0xa5, 0x59, 0x09, 0xc5, 0xaf, 0xf5, 0x26, 0x9a,
        0x86, 0xa7, 0xa9, 0x53, 0x15, 0x34, 0xf7, 0xda,
        0x2e, 0x4c, 0x30, 0x3d, 0x8a, 0x31, 0x8a, 0x72,
        0x1c, 0x3c, 0x0c, 0x95, 0x95, 0x68, 0x09, 0x53,
        0x2f, 0xcf, 0x0e, 0x24, 0x49, 0xa6, 0xb5, 0x25,
        0xb1, 0x6a, 0xed, 0xf5, 0xaa, 0x0d, 0xe6, 0x57,
        0xba, 0x63, 0x7b, 0x39
    };
    static const uint8_t exp_gcm128_ct[60] = {
        0x42, 0x83, 0x1e, 0xc2, 0x21, 0x77, 0x74, 0x24,
        0x4b, 0x72, 0x21, 0xb7, 0x84, 0xd0, 0xd4, 0x9c,
        0xe3, 0xaa, 0x21, 0x2f, 0x2c, 0x02, 0xa4, 0xe0,
        0x35, 0xc1, 0x7e, 0x23, 0x29, 0xac, 0xa1, 0x2e,
        0x21, 0xd5, 0x14, 0xb2, 0x54, 0x66, 0x93, 0x1c,
        0x7d, 0x8f, 0x6a, 0x5a, 0xac, 0x84, 0xaa, 0x05,
        0x1b, 0xa3, 0x0b, 0x39, 0x6a, 0x0a, 0xac, 0x97,
        0x3d, 0x58, 0xe0, 0x91
    };
    static const uint8_t exp_gcm128_tag[16] = {
        0x5b, 0xc9, 0x4f, 0xbc, 0x32, 0x21, 0xa5, 0xdb,
        0x94, 0xfa, 0xe9, 0x5a, 0xe7, 0x12, 0x1a, 0x47
    };
    static const uint8_t exp_gcm256_ct[60] = {
        0x52, 0x2d, 0xc1, 0xf0, 0x99, 0x56, 0x7d, 0x07,
        0xf4, 0x7f, 0x37, 0xa3, 0x2a, 0x84, 0x42, 0x7d,
        0x64, 0x3a, 0x8c, 0xdc, 0xbf, 0xe5, 0xc0, 0xc9,
        0x75, 0x98, 0xa2, 0xbd, 0x25, 0x55, 0xd1, 0xaa,
        0x8c, 0xb0, 0x8e, 0x48, 0x59, 0x0d, 0xbb, 0x3d,
        0xa7, 0xb0, 0x8b, 0x10, 0x56, 0x82, 0x88, 0x38,
        0xc5, 0xf6, 0x1e, 0x63, 0x93, 0xba, 0x7a, 0x0a,
        0xbc, 0xc9, 0xf6, 0x62
    };
    static const uint8_t exp_gcm256_tag[16] = {
        0x76, 0xfc, 0x6e, 0xce, 0x0f, 0x4e, 0x17, 0x68,
        0xcd, 0xdf, 0x88, 0x53, 0xbb, 0x2d, 0x55, 0x1b
    };
    static const uint8_t chacha_nonce[12] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4a,
        0x00, 0x00, 0x00, 0x00
    };
    static const char chacha_pt[114] =
        "Ladies and Gentlemen of the class of '99: "
        "If I could offer you only one tip for the future, sunscreen would be it.";
    static const uint8_t exp_chacha_ct[114] = {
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

    mbedtls_aes_context aes;
    uint8_t blk[16], dec[16];
    mbedtls_aes_init(&aes);

    CHECK(mbedtls_aes_setkey_enc(&aes, key256, 128) == 0);
    CHECK(mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt_ecb, blk) == 0);
    CHECK(memcmp(blk, exp_ecb128, 16) == 0);
    CHECK(mbedtls_aes_setkey_dec(&aes, key256, 128) == 0);
    CHECK(mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_DECRYPT, blk, dec) == 0);
    CHECK(memcmp(dec, pt_ecb, 16) == 0);

    CHECK(mbedtls_aes_setkey_enc(&aes, key256, 256) == 0);
    CHECK(mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_ENCRYPT, pt_ecb, blk) == 0);
    CHECK(memcmp(blk, exp_ecb256, 16) == 0);
    CHECK(mbedtls_aes_setkey_dec(&aes, key256, 256) == 0);
    CHECK(mbedtls_aes_crypt_ecb(&aes, MBEDTLS_AES_DECRYPT, blk, dec) == 0);
    CHECK(memcmp(dec, pt_ecb, 16) == 0);
    mbedtls_aes_free(&aes);

    for (int k = 0; k < 2; k++) {
        mbedtls_gcm_context gcm;
        uint8_t ct[60], pt_out[60], tag[16];
        unsigned int bits = (k == 0) ? 128u : 256u;
        const uint8_t *exp_ct = (k == 0) ? exp_gcm128_ct : exp_gcm256_ct;
        const uint8_t *exp_tag = (k == 0) ? exp_gcm128_tag : exp_gcm256_tag;

        mbedtls_gcm_init(&gcm);
        CHECK(mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, gcm_key, bits) == 0);
        CHECK(mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, sizeof(gcm_pt),
                                        gcm_iv, sizeof(gcm_iv),
                                        gcm_aad, sizeof(gcm_aad),
                                        gcm_pt, ct, sizeof(tag), tag) == 0);
        CHECK(memcmp(ct, exp_ct, sizeof(gcm_pt)) == 0);
        CHECK(memcmp(tag, exp_tag, sizeof(tag)) == 0);

        CHECK(mbedtls_gcm_auth_decrypt(&gcm, sizeof(gcm_pt),
                                       gcm_iv, sizeof(gcm_iv),
                                       gcm_aad, sizeof(gcm_aad),
                                       tag, sizeof(tag), ct, pt_out) == 0);
        CHECK(memcmp(pt_out, gcm_pt, sizeof(gcm_pt)) == 0);

        tag[0] ^= 0x01;
        CHECK(mbedtls_gcm_auth_decrypt(&gcm, sizeof(gcm_pt),
                                       gcm_iv, sizeof(gcm_iv),
                                       gcm_aad, sizeof(gcm_aad),
                                       tag, sizeof(tag), ct, pt_out) == MBEDTLS_ERR_GCM_AUTH_FAILED);
        mbedtls_gcm_free(&gcm);
    }

    uint8_t ch_ct[114], ch_pt[114];
    CHECK(mbedtls_chacha20_crypt(key256, chacha_nonce, 1u, sizeof(chacha_pt),
                                 (const unsigned char *)chacha_pt, ch_ct) == 0);
    CHECK(memcmp(ch_ct, exp_chacha_ct, sizeof(exp_chacha_ct)) == 0);
    CHECK(mbedtls_chacha20_crypt(key256, chacha_nonce, 1u, sizeof(ch_ct),
                                 ch_ct, ch_pt) == 0);
    CHECK(memcmp(ch_pt, chacha_pt, sizeof(chacha_pt)) == 0);

    CHECK(psa_crypto_init() == PSA_SUCCESS);
    uint8_t r1[32], r2[32], zeros[32];
    memset(zeros, 0, sizeof(zeros));
    CHECK(psa_generate_random(r1, sizeof(r1)) == PSA_SUCCESS);
    CHECK(psa_generate_random(r2, sizeof(r2)) == PSA_SUCCESS);
    CHECK(memcmp(r1, zeros, sizeof(r1)) != 0);
    CHECK(memcmp(r1, r2, sizeof(r1)) != 0);
}

static void
test_bn_shim(void)
{
    BIGNUM sa, sb;
    BN_CTX *ctx = BN_CTX_new();
    CHECK(ctx != NULL);

    BN_init(&sa);
    BN_init(&sb);
    CHECK(BN_zero(&sa) == 1);
    CHECK(BN_is_zero(&sa) == 1);
    CHECK(BN_one(&sb) == 1);
    CHECK(BN_is_one(&sb) == 1);
    CHECK(BN_cmp(&sa, &sb) < 0);

    CHECK(BN_set_word(&sa, 0x12345678UL) == 1);
    CHECK(BN_get_word(&sa) == 0x12345678UL);
    CHECK(BN_set_word(&sa, 0xffffffffUL) == 1);
    CHECK(BN_get_word(&sa) == 0xffffffffUL);
    /* 33-bit value should return BN_MASK2 from BN_get_word */
    CHECK(BN_mul_word(&sa, 2UL) == 1);
    CHECK(BN_get_word(&sa) == BN_MASK2);

    BIGNUM *a = BN_new();
    BIGNUM *b = BN_new();
    BIGNUM *r = BN_new();
    BIGNUM *q = BN_new();
    BIGNUM *rem = BN_new();
    CHECK(a && b && r && q && rem);

    CHECK(BN_set_word(a, 1000000UL) == 1);
    CHECK(BN_set_word(b, 2500000UL) == 1);
    CHECK(BN_add(r, a, b) == 1);
    CHECK(BN_get_word(r) == 3500000UL);

    CHECK(BN_sub(r, a, b) == 1);
    CHECK(BN_is_negative(r) == 1);
    char *s = BN_bn2dec(r);
    CHECK(s != NULL && strcmp(s, "-1500000") == 0);
    OPENSSL_free(s);

    BN_set_negative(r, 0);
    CHECK(BN_is_negative(r) == 0);
    CHECK(BN_get_word(r) == 1500000UL);

    CHECK(BN_set_word(a, 123456789UL) == 1);
    CHECK(BN_set_word(b, 987654321UL) == 1);
    CHECK(BN_mul(r, a, b, ctx) == 1);
    s = BN_bn2dec(r);
    CHECK(s != NULL && strcmp(s, "121932631112635269") == 0);
    OPENSSL_free(s);

    CHECK(BN_add_word(r, 11UL) == 1);
    CHECK(BN_div(q, rem, r, b, ctx) == 1);
    CHECK(BN_get_word(q) == 123456789UL);
    CHECK(BN_get_word(rem) == 11UL);
    CHECK(BN_mod(rem, r, a, ctx) == 1);
    CHECK(BN_get_word(rem) == 11UL);

    /* Multi-limb div_word + bit helpers */
    BIGNUM *dup = BN_dup(r);
    CHECK(dup != NULL);
    CHECK(BN_div_word(dup, 1000000000UL) == 112635280UL);
    CHECK(BN_get_word(dup) == 121932631UL);
    BN_free(dup);

    CHECK(BN_set_word(a, 2UL) == 1);
    CHECK(BN_set_word(b, 100UL) == 1);
    /* Test aliased destination BN_exp(a, a, b, ctx) */
    CHECK(BN_exp(a, a, b, ctx) == 1);
    s = BN_bn2dec(a);
    CHECK(s != NULL && strcmp(s, "1267650600228229401496703205376") == 0);
    OPENSSL_free(s);
    CHECK(BN_num_bits(a) == 101);
    CHECK(BN_num_bytes(a) == 13);
    CHECK(BN_is_bit_set(a, 100) == 1);
    CHECK(BN_is_bit_set(a, 99) == 0);
    CHECK(BN_rshift1(r, a) == 1);
    CHECK(BN_num_bits(r) == 100);
    CHECK(BN_rshift(r, r, 99) == 1);
    CHECK(BN_is_one(r) == 1);
    CHECK(BN_set_word(r, 0xffUL) == 1);
    CHECK(BN_mask_bits(r, 4) == 1);
    CHECK(BN_get_word(r) == 0x0fUL);
    CHECK(BN_copy(&sa, r) == &sa);
    CHECK(BN_get_word(&sa) == 0x0fUL);

    CHECK(BN_set_word(r, 0UL) == 1);
    s = BN_bn2dec(r);
    CHECK(s != NULL && strcmp(s, "0") == 0);
    OPENSSL_free(s);

    BN_free(&sa);
    BN_free(&sb);
    BN_free(a);
    BN_free(b);
    BN_free(r);
    BN_free(q);
    BN_free(rem);
    BN_CTX_free(ctx);
}

static int
srv_net_send(void *ctx, const unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n = send(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    return (int)n;
}

static int
srv_net_recv(void *ctx, unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n = recv(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_READ;
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    return (int)n;
}

struct tls_srv_args {
    int fd;
    int status;
};

static void *
tls_server_thread(void *arg)
{
    struct tls_srv_args *sa = (struct tls_srv_args *)arg;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt srvcert;
    mbedtls_pk_context pkey;
    int rc = -1;
    unsigned char buf[64];

    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&srvcert);
    mbedtls_pk_init(&pkey);

    if (mbedtls_x509_crt_parse(&srvcert, (const unsigned char *)TEST_CERT_PEM,
                               sizeof(TEST_CERT_PEM)) != 0)
        goto out;
    if (mbedtls_pk_parse_key(&pkey, (const unsigned char *)TEST_KEY_PEM,
                             sizeof(TEST_KEY_PEM), NULL, 0,
                             mbedtls_psa_get_random, MBEDTLS_PSA_RANDOM_STATE) != 0)
        goto out;
    if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,
                                    MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        goto out;
    mbedtls_ssl_conf_rng(&conf, mbedtls_psa_get_random, MBEDTLS_PSA_RANDOM_STATE);
    if (mbedtls_ssl_conf_own_cert(&conf, &srvcert, &pkey) != 0)
        goto out;
    if (mbedtls_ssl_setup(&ssl, &conf) != 0)
        goto out;
    mbedtls_ssl_set_bio(&ssl, &sa->fd, srv_net_send, srv_net_recv, NULL);

    while ((rc = mbedtls_ssl_handshake(&ssl)) != 0) {
        if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE)
            goto out;
    }

    rc = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
    if (rc != 5 || memcmp(buf, "PING\n", 5) != 0) {
        rc = -1;
        goto out;
    }
    if (mbedtls_ssl_write(&ssl, (const unsigned char *)"PONG\n", 5) != 5) {
        rc = -1;
        goto out;
    }
    (void)mbedtls_ssl_close_notify(&ssl);
    rc = 0;

out:
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&srvcert);
    mbedtls_pk_free(&pkey);
    sa->status = rc;
    return NULL;
}

static void
test_tls_loopback_shim(void)
{
    int sv[2];
    char ca_path[] = "/tmp/panobsd_m9_ca_XXXXXX";
    int cfd;
    pthread_t th;
    struct tls_srv_args sargs;

    CHECK(SSL_library_init() == 1);
    SSL_load_error_strings();

    cfd = mkstemp(ca_path);
    CHECK(cfd >= 0);
    CHECK(write(cfd, TEST_CERT_PEM, sizeof(TEST_CERT_PEM) - 1) ==
          (ssize_t)(sizeof(TEST_CERT_PEM) - 1));
    close(cfd);

    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0);
    sargs.fd = sv[1];
    sargs.status = -1;
    CHECK(pthread_create(&th, NULL, tls_server_thread, &sargs) == 0);

    SSL_CTX *ctx = SSL_CTX_new(SSLv23_client_method());
    CHECK(ctx != NULL);
    CHECK(SSL_CTX_load_verify_locations(ctx, ca_path, NULL) == 1);
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
    SSL_CTX_set_verify_depth(ctx, 4);

    SSL *ssl = SSL_new(ctx);
    CHECK(ssl != NULL);
    CHECK(SSL_set_fd(ssl, sv[0]) == 1);
    CHECK(SSL_set_tlsext_host_name(ssl, "localhost") == 1);
    CHECK(SSL_connect(ssl) == 1);

    X509 *cert = SSL_get_peer_certificate(ssl);
    CHECK(cert != NULL);

    STACK_OF(GENERAL_NAME) *sans =
        (STACK_OF(GENERAL_NAME) *)X509_get_ext_d2i(cert, NID_subject_alt_name, NULL, NULL);
    CHECK(sans != NULL);
    CHECK(sk_GENERAL_NAME_num(sans) == 3);

    GENERAL_NAME *g0 = sk_GENERAL_NAME_value(sans, 0);
    GENERAL_NAME *g1 = sk_GENERAL_NAME_value(sans, 1);
    GENERAL_NAME *g2 = sk_GENERAL_NAME_value(sans, 2);
    CHECK(g0 && g0->type == GEN_DNS && ASN1_STRING_length(g0->d.dNSName) == 9);
    CHECK(memcmp(ASN1_STRING_data(g0->d.dNSName), "localhost", 9) == 0);
    CHECK(g1 && g1->type == GEN_DNS && ASN1_STRING_length(g1->d.dNSName) == 18);
    CHECK(memcmp(ASN1_STRING_data(g1->d.dNSName), "test.panobsd.local", 18) == 0);
    CHECK(g2 && g2->type == GEN_IPADD && ASN1_STRING_length(g2->d.iPAddress) == 4);
    const unsigned char expected_ip[4] = { 192, 0, 2, 1 };
    CHECK(memcmp(ASN1_STRING_data(g2->d.iPAddress), expected_ip, 4) == 0);
    sk_GENERAL_NAME_free(sans);

    char cn[64];
    CHECK(X509_NAME_get_text_by_NID(X509_get_subject_name(cert), NID_commonName,
                                    cn, sizeof(cn)) == 9);
    CHECK(strcmp(cn, "localhost") == 0);
    X509_free(cert);

    CHECK(SSL_write(ssl, "PING\n", 5) == 5);
    char rbuf[32];
    CHECK(SSL_read(ssl, rbuf, sizeof(rbuf)) == 5);
    CHECK(memcmp(rbuf, "PONG\n", 5) == 0);
    CHECK(SSL_shutdown(ssl) == 1);

    SSL_free(ssl);
    SSL_CTX_free(ctx);

    pthread_join(th, NULL);
    CHECK(sargs.status == 0);
    close(sv[0]);
    close(sv[1]);
    unlink(ca_path);
}

int
main(void)
{
    test_mbedtls_sw_vectors();
    test_bn_shim();
    test_tls_loopback_shim();
    printf("HOST M9 CRYPTO+BN+TLS PASS\n");
    return 0;
}
