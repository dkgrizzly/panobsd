/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 */
#ifndef _OPENSSL_SSL_H_
#define _OPENSSL_SSL_H_

#include "openssl/bn.h"
#include "openssl/err.h"
#include "openssl/x509v3.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SSL_VERIFY_NONE             0x00
#define SSL_VERIFY_PEER             0x01

#define SSL_ERROR_NONE              0
#define SSL_ERROR_SSL               1
#define SSL_ERROR_WANT_READ         2
#define SSL_ERROR_WANT_WRITE        3
#define SSL_ERROR_ZERO_RETURN       6
#define SSL_ERROR_SYSCALL           5

typedef struct ssl_method_st {
    int dummy;
} SSL_METHOD;

typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st     SSL;

int               SSL_library_init(void);
void              SSL_load_error_strings(void);
const SSL_METHOD *SSLv23_client_method(void);

SSL_CTX *SSL_CTX_new(const SSL_METHOD *meth);
void     SSL_CTX_free(SSL_CTX *ctx);
int      SSL_CTX_load_verify_locations(SSL_CTX *ctx, const char *cafile, const char *capath);
void     SSL_CTX_set_verify(SSL_CTX *ctx, int mode, int (*cb)(int, void *));
void     SSL_CTX_set_verify_depth(SSL_CTX *ctx, int depth);
int      SSL_CTX_set_cipher_list(SSL_CTX *ctx, const char *str);

SSL     *SSL_new(SSL_CTX *ctx);
void     SSL_free(SSL *ssl);
int      SSL_set_fd(SSL *ssl, int fd);
int      SSL_set_tlsext_host_name(SSL *ssl, const char *name);
int      SSL_connect(SSL *ssl);
int      SSL_read(SSL *ssl, void *buf, int num);
int      SSL_write(SSL *ssl, const void *buf, int num);
int      SSL_shutdown(SSL *ssl);
int      SSL_get_error(const SSL *ssl, int ret);
X509    *SSL_get_peer_certificate(const SSL *ssl);

#ifdef __cplusplus
}
#endif

#endif /* _OPENSSL_SSL_H_ */
