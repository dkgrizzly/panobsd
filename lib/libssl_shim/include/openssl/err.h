/*
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 */
#ifndef _OPENSSL_ERR_H_
#define _OPENSSL_ERR_H_

#include <stdio.h>
#include "openssl/bn.h"

#ifdef __cplusplus
extern "C" {
#endif

unsigned long ERR_get_error(void);
void          ERR_print_errors_fp(FILE *fp);
void          _openssl_shim_set_error(int err);

#ifdef __cplusplus
}
#endif

#endif /* _OPENSSL_ERR_H_ */
