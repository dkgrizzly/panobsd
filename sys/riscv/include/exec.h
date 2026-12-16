/*
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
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

#ifndef _RISCV_EXEC_H_
#define _RISCV_EXEC_H_

#include <machine/endian.h>

#define __LDPGSZ        4096

#define N_BADMAG(ex) \
    ((ex).a_magic != NMAGIC && (ex).a_magic != OMAGIC && (ex).a_magic != ZMAGIC)

#define N_TXTADDR(X)    __LDPGSZ
#define N_DATADDR(ex) \
    (N_TXTADDR(ex) + ((ex).a_magic == OMAGIC ? (ex).a_text \
    : __LDPGSZ + (((ex).a_text - 1) & ~(__LDPGSZ - 1))))
#define N_TXTOFF(ex)    ((ex).a_magic == ZMAGIC ? 0 : sizeof(struct exec))
#define N_DATOFF(ex) \
    (N_TXTOFF(ex) + ((ex).a_magic != ZMAGIC ? (ex).a_text : \
    __LDPGSZ + (((ex).a_text - 1) & ~(__LDPGSZ - 1))))
#define N_SYMOFF(ex)    (N_TXTOFF(ex) + (ex).a_text + (ex).a_data + (ex).a_trsize + (ex).a_drsize)
#define N_STROFF(ex)    (N_SYMOFF(ex) + (ex).a_syms)

struct exec {
    u_short a_magic;
    u_short a_mid;
    u_long  a_text;
    u_long  a_data;
    u_long  a_bss;
    u_long  a_syms;
    u_long  a_entry;
    u_long  a_trsize;
    u_long  a_drsize;
};

#define a_machtype      a_mid
#define MID_RISCV       243
#define OMAGIC          0407
#define NMAGIC          0410
#define ZMAGIC          0413

#endif /* _RISCV_EXEC_H_ */
