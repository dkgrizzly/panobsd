/*
 * Copyright (c) 2003, 2004 Marc Espie <espie@openbsd.org>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 */

#ifndef _RISCV_STDARG_H_
#define _RISCV_STDARG_H_

#include <sys/cdefs.h>

#define va_start(ap, last)      __builtin_va_start((ap), last)
#define va_end(ap)              __builtin_va_end((ap))
#define va_arg(ap, type)        __builtin_va_arg((ap), type)
#define va_copy(dst, src)       __builtin_va_copy((dst), (src))

typedef __builtin_va_list       va_list;

#endif /* _RISCV_STDARG_H_ */
