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
#include <sys/socket.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MBEDTLS_ALLOW_PRIVATE_ACCESS
#include "openssl/ssl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/oid.h"
#include "mbedtls/ssl.h"
#include "mbedtls/psa_util.h"
#include "mbedtls/x509.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

struct ssl_ctx_st {
    mbedtls_ssl_config conf;
    mbedtls_x509_crt   ca;
    int                has_ca;
    int                verify_mode;
    int                verify_depth;
};

struct ssl_st {
    SSL_CTX             *ctx;
    mbedtls_ssl_context  ssl;
    int                  fd;
    int                  last_err;
};

static const SSL_METHOD g_client_meth = { 1 };
static int g_psa_inited = 0;

static int
ensure_psa_init(void)
{
    if (!g_psa_inited) {
        psa_status_t st = psa_crypto_init();
        if (st != PSA_SUCCESS)
            return -1;
        g_psa_inited = 1;
    }
    return 0;
}

static int
bsd_net_send(void *ctx, const unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n;

    n = send(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    return (int)n;
}

static int
bsd_net_recv(void *ctx, unsigned char *buf, size_t len)
{
    int fd = *(int *)ctx;
    ssize_t n;

    n = recv(fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return MBEDTLS_ERR_SSL_WANT_READ;
        return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
    }
    return (int)n;
}

int
SSL_library_init(void)
{
    return (ensure_psa_init() == 0) ? 1 : 0;
}

void
SSL_load_error_strings(void)
{
}

const SSL_METHOD *
SSLv23_client_method(void)
{
    return &g_client_meth;
}

SSL_CTX *
SSL_CTX_new(const SSL_METHOD *meth)
{
    SSL_CTX *ctx;
    int rc;
    (void)meth;

    if (ensure_psa_init() != 0)
        return NULL;
    ctx = (SSL_CTX *)calloc(1, sizeof(*ctx));
    if (ctx == NULL)
        return NULL;
    mbedtls_ssl_config_init(&ctx->conf);
    mbedtls_x509_crt_init(&ctx->ca);
    ctx->verify_mode  = SSL_VERIFY_NONE;
    ctx->verify_depth = -1;

    rc = mbedtls_ssl_config_defaults(&ctx->conf,
                                     MBEDTLS_SSL_IS_CLIENT,
                                     MBEDTLS_SSL_TRANSPORT_STREAM,
                                     MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        mbedtls_x509_crt_free(&ctx->ca);
        mbedtls_ssl_config_free(&ctx->conf);
        free(ctx);
        return NULL;
    }
    mbedtls_ssl_conf_rng(&ctx->conf, mbedtls_psa_get_random, MBEDTLS_PSA_RANDOM_STATE);
    mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_NONE);
    return ctx;
}

void
SSL_CTX_free(SSL_CTX *ctx)
{
    if (ctx == NULL)
        return;
    mbedtls_x509_crt_free(&ctx->ca);
    mbedtls_ssl_config_free(&ctx->conf);
    free(ctx);
}

int
SSL_CTX_load_verify_locations(SSL_CTX *ctx, const char *cafile, const char *capath)
{
    int rc = 0;

    if (ctx == NULL || (cafile == NULL && capath == NULL))
        return 0;
    if (cafile != NULL) {
        rc = mbedtls_x509_crt_parse_file(&ctx->ca, cafile);
        if (rc < 0) {
            _openssl_shim_set_error(rc);
            return 0;
        }
        ctx->has_ca = 1;
    }
    if (capath != NULL) {
        rc = mbedtls_x509_crt_parse_path(&ctx->ca, capath);
        if (rc < 0 && !ctx->has_ca) {
            _openssl_shim_set_error(rc);
            return 0;
        }
        ctx->has_ca = 1;
    }
    mbedtls_ssl_conf_ca_chain(&ctx->conf, &ctx->ca, NULL);
    return 1;
}

void
SSL_CTX_set_verify(SSL_CTX *ctx, int mode, int (*cb)(int, void *))
{
    (void)cb;
    if (ctx == NULL)
        return;
    ctx->verify_mode = mode;
    if (mode & SSL_VERIFY_PEER)
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    else
        mbedtls_ssl_conf_authmode(&ctx->conf, MBEDTLS_SSL_VERIFY_NONE);
}

void
SSL_CTX_set_verify_depth(SSL_CTX *ctx, int depth)
{
    if (ctx != NULL)
        ctx->verify_depth = depth;
}

int
SSL_CTX_set_cipher_list(SSL_CTX *ctx, const char *str)
{
    (void)ctx;
    (void)str;
    return 1;
}

SSL *
SSL_new(SSL_CTX *ctx)
{
    SSL *s;
    int rc;

    if (ctx == NULL)
        return NULL;
    s = (SSL *)calloc(1, sizeof(*s));
    if (s == NULL)
        return NULL;
    s->ctx = ctx;
    s->fd  = -1;
    mbedtls_ssl_init(&s->ssl);
    rc = mbedtls_ssl_setup(&s->ssl, &ctx->conf);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        mbedtls_ssl_free(&s->ssl);
        free(s);
        return NULL;
    }
    return s;
}

void
SSL_free(SSL *ssl)
{
    if (ssl == NULL)
        return;
    mbedtls_ssl_free(&ssl->ssl);
    free(ssl);
}

int
SSL_set_fd(SSL *ssl, int fd)
{
    if (ssl == NULL || fd < 0)
        return 0;
    ssl->fd = fd;
    mbedtls_ssl_set_bio(&ssl->ssl, &ssl->fd, bsd_net_send, bsd_net_recv, NULL);
    return 1;
}

int
SSL_set_tlsext_host_name(SSL *ssl, const char *name)
{
    int rc;

    if (ssl == NULL || name == NULL)
        return 0;
    rc = mbedtls_ssl_set_hostname(&ssl->ssl, name);
    if (rc != 0) {
        _openssl_shim_set_error(rc);
        return 0;
    }
    return 1;
}

int
SSL_connect(SSL *ssl)
{
    int rc;

    if (ssl == NULL)
        return -1;
    while ((rc = mbedtls_ssl_handshake(&ssl->ssl)) != 0) {
        if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
            ssl->last_err = rc;
            _openssl_shim_set_error(rc);
            return -1;
        }
    }
    ssl->last_err = 0;
    return 1;
}

int
SSL_read(SSL *ssl, void *buf, int num)
{
    int rc;

    if (ssl == NULL || buf == NULL || num <= 0)
        return -1;
    rc = mbedtls_ssl_read(&ssl->ssl, (unsigned char *)buf, (size_t)num);
    if (rc > 0) {
        ssl->last_err = 0;
        return rc;
    }
    if (rc == 0 || rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
        ssl->last_err = MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY;
        return 0;
    }
    ssl->last_err = rc;
    _openssl_shim_set_error(rc);
    return -1;
}

int
SSL_write(SSL *ssl, const void *buf, int num)
{
    int rc;

    if (ssl == NULL || buf == NULL || num <= 0)
        return -1;
    rc = mbedtls_ssl_write(&ssl->ssl, (const unsigned char *)buf, (size_t)num);
    if (rc >= 0) {
        ssl->last_err = 0;
        return rc;
    }
    ssl->last_err = rc;
    _openssl_shim_set_error(rc);
    return -1;
}

int
SSL_shutdown(SSL *ssl)
{
    if (ssl == NULL)
        return 0;
    (void)mbedtls_ssl_close_notify(&ssl->ssl);
    return 1;
}

int
SSL_get_error(const SSL *ssl, int ret)
{
    if (ret > 0)
        return SSL_ERROR_NONE;
    if (ssl == NULL)
        return SSL_ERROR_SSL;
    if (ssl->last_err == MBEDTLS_ERR_SSL_WANT_READ)
        return SSL_ERROR_WANT_READ;
    if (ssl->last_err == MBEDTLS_ERR_SSL_WANT_WRITE)
        return SSL_ERROR_WANT_WRITE;
    if (ret == 0 && ssl->last_err == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
        return SSL_ERROR_ZERO_RETURN;
    return SSL_ERROR_SSL;
}

X509 *
SSL_get_peer_certificate(const SSL *ssl)
{
    const mbedtls_x509_crt *peer;
    X509 *x;

    if (ssl == NULL)
        return NULL;
    peer = mbedtls_ssl_get_peer_cert(&ssl->ssl);
    if (peer == NULL || peer->raw.p == NULL || peer->raw.len == 0)
        return NULL;
    x = (X509 *)calloc(1, sizeof(*x));
    if (x == NULL)
        return NULL;
    mbedtls_x509_crt_init(&x->crt);
    if (mbedtls_x509_crt_parse_der(&x->crt, peer->raw.p, peer->raw.len) != 0) {
        mbedtls_x509_crt_free(&x->crt);
        free(x);
        return NULL;
    }
    x->subj.head = &x->crt.subject;
    return x;
}

void
X509_free(X509 *a)
{
    if (a == NULL)
        return;
    mbedtls_x509_crt_free(&a->crt);
    free(a);
}

static ASN1_STRING *
alloc_asn1_string(int type, const unsigned char *data, size_t len)
{
    ASN1_STRING *s = (ASN1_STRING *)calloc(1, sizeof(*s));

    if (s == NULL)
        return NULL;
    s->type   = type;
    s->length = (int)len;
    s->data   = (unsigned char *)malloc(len + 1);
    if (s->data == NULL) {
        free(s);
        return NULL;
    }
    if (len > 0)
        memcpy(s->data, data, len);
    s->data[len] = '\0';
    return s;
}

void *
X509_get_ext_d2i(const X509 *x, int nid, int *crit, int *idx)
{
    STACK_OF(GENERAL_NAME) *sk;
    const mbedtls_x509_sequence *cur;
    (void)crit;
    (void)idx;

    if (x == NULL || nid != NID_subject_alt_name)
        return NULL;
    if ((x->crt.ext_types & MBEDTLS_X509_EXT_SUBJECT_ALT_NAME) == 0)
        return NULL;

    sk = (STACK_OF(GENERAL_NAME) *)calloc(1, sizeof(*sk));
    if (sk == NULL)
        return NULL;

    for (cur = &x->crt.subject_alt_names; cur != NULL; cur = cur->next) {
        mbedtls_x509_subject_alternative_name san;
        GENERAL_NAME *gn;
        GENERAL_NAME **nitems;

        if (cur->buf.p == NULL)
            continue;
        memset(&san, 0, sizeof(san));
        if (mbedtls_x509_parse_subject_alt_name(&cur->buf, &san) != 0)
            continue;

        gn = NULL;
        if (san.type == MBEDTLS_X509_SAN_DNS_NAME) {
            gn = (GENERAL_NAME *)calloc(1, sizeof(*gn));
            if (gn != NULL) {
                gn->type = GEN_DNS;
                gn->d.dNSName = alloc_asn1_string(V_ASN1_IA5STRING,
                                                  san.san.unstructured_name.p,
                                                  san.san.unstructured_name.len);
                if (gn->d.dNSName == NULL) {
                    free(gn);
                    gn = NULL;
                }
            }
        } else if (san.type == MBEDTLS_X509_SAN_IP_ADDRESS) {
            gn = (GENERAL_NAME *)calloc(1, sizeof(*gn));
            if (gn != NULL) {
                gn->type = GEN_IPADD;
                gn->d.iPAddress = alloc_asn1_string(V_ASN1_OCTET_STRING,
                                                    san.san.unstructured_name.p,
                                                    san.san.unstructured_name.len);
                if (gn->d.iPAddress == NULL) {
                    free(gn);
                    gn = NULL;
                }
            }
        }
        mbedtls_x509_free_subject_alt_name(&san);

        if (gn != NULL) {
            nitems = (GENERAL_NAME **)realloc(sk->items,
                                              (size_t)(sk->num + 1) * sizeof(*nitems));
            if (nitems == NULL) {
                free(gn->d.other ? gn->d.other->data : NULL);
                free(gn->d.other);
                free(gn);
                break;
            }
            sk->items = nitems;
            sk->items[sk->num++] = gn;
        }
    }

    if (sk->num == 0) {
        free(sk->items);
        free(sk);
        return NULL;
    }
    return sk;
}

int
sk_GENERAL_NAME_num(const STACK_OF(GENERAL_NAME) *sk)
{
    return (sk != NULL) ? sk->num : 0;
}

GENERAL_NAME *
sk_GENERAL_NAME_value(const STACK_OF(GENERAL_NAME) *sk, int i)
{
    if (sk == NULL || i < 0 || i >= sk->num)
        return NULL;
    return sk->items[i];
}

void
sk_GENERAL_NAME_free(STACK_OF(GENERAL_NAME) *sk)
{
    int i;

    if (sk == NULL)
        return;
    for (i = 0; i < sk->num; i++) {
        GENERAL_NAME *gn = sk->items[i];
        if (gn != NULL) {
            if (gn->d.other != NULL) {
                free(gn->d.other->data);
                free(gn->d.other);
            }
            free(gn);
        }
    }
    free(sk->items);
    free(sk);
}

int
ASN1_STRING_type(const ASN1_STRING *x)
{
    return (x != NULL) ? x->type : -1;
}

unsigned char *
ASN1_STRING_data(ASN1_STRING *x)
{
    return (x != NULL) ? x->data : NULL;
}

int
ASN1_STRING_length(const ASN1_STRING *x)
{
    return (x != NULL) ? x->length : 0;
}

X509_NAME *
X509_get_subject_name(const X509 *a)
{
    return (a != NULL) ? (X509_NAME *)&a->subj : NULL;
}

int
X509_NAME_get_text_by_NID(X509_NAME *name, int nid, char *buf, int len)
{
    mbedtls_x509_name *cur;
    static const unsigned char cn_oid[] = { 0x55, 0x04, 0x03 };

    if (name == NULL || nid != NID_commonName)
        return -1;
    for (cur = name->head; cur != NULL; cur = cur->next) {
        if (cur->oid.len == sizeof(cn_oid) &&
            memcmp(cur->oid.p, cn_oid, sizeof(cn_oid)) == 0) {
            int val_len = (int)cur->val.len;
            if (buf != NULL && len > 0) {
                int copy_len = (val_len < len - 1) ? val_len : (len - 1);
                if (copy_len > 0)
                    memcpy(buf, cur->val.p, (size_t)copy_len);
                buf[copy_len] = '\0';
            }
            return val_len;
        }
    }
    return -1;
}
