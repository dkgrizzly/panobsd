/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 */
#ifndef _OPENSSL_X509V3_H_
#define _OPENSSL_X509V3_H_

#include "mbedtls/x509_crt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NID_commonName       13
#define NID_subject_alt_name 85

#define GEN_DNS              2
#define GEN_IPADD            7

#define V_ASN1_IA5STRING     22
#define V_ASN1_OCTET_STRING  4

typedef struct asn1_string_st {
    int            length;
    int            type;
    unsigned char *data;
} ASN1_STRING;

typedef struct general_name_st {
    int type;
    union {
        ASN1_STRING *dNSName;
        ASN1_STRING *iPAddress;
        ASN1_STRING *other;
    } d;
} GENERAL_NAME;

typedef struct general_name_stack_st {
    GENERAL_NAME **items;
    int            num;
} STACK_OF_GENERAL_NAME;

#define STACK_OF(type) STACK_OF_##type

typedef struct x509_name_st {
    mbedtls_x509_name *head;
} X509_NAME;

typedef struct x509_st {
    mbedtls_x509_crt crt;
    X509_NAME        subj;
} X509;

void          X509_free(X509 *a);
void         *X509_get_ext_d2i(const X509 *x, int nid, int *crit, int *idx);
int           sk_GENERAL_NAME_num(const STACK_OF(GENERAL_NAME) *sk);
GENERAL_NAME *sk_GENERAL_NAME_value(const STACK_OF(GENERAL_NAME) *sk, int i);
void          sk_GENERAL_NAME_free(STACK_OF(GENERAL_NAME) *sk);

int            ASN1_STRING_type(const ASN1_STRING *x);
unsigned char *ASN1_STRING_data(ASN1_STRING *x);
int            ASN1_STRING_length(const ASN1_STRING *x);

X509_NAME    *X509_get_subject_name(const X509 *a);
int           X509_NAME_get_text_by_NID(X509_NAME *name, int nid, char *buf, int len);

#ifdef __cplusplus
}
#endif

#endif /* _OPENSSL_X509V3_H_ */
