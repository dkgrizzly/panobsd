/*
 * Copyright (c) 1988, 1993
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
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.
 */

#ifndef _RISCV_LIMITS_H_
#define _RISCV_LIMITS_H_

#define CHAR_BIT        8
#define MB_LEN_MAX      6
#define CLK_TCK         100

#define SCHAR_MAX       127
#define SCHAR_MIN       (-128)
#define UCHAR_MAX       255
#define CHAR_MAX        127
#define CHAR_MIN        (-128)

#define USHRT_MAX       65535
#define SHRT_MAX        32767
#define SHRT_MIN        (-32768)

#define UINT_MAX        0xffffffffU
#define INT_MAX         2147483647
#define INT_MIN         (-2147483647-1)

#define ULONG_MAX       0xffffffffUL
#define LONG_MAX        2147483647L
#define LONG_MIN        (-2147483647L-1L)

#if !defined(_ANSI_SOURCE)
#define SSIZE_MAX       INT_MAX
#define SIZE_MAX        UINT_MAX
#if !defined(_POSIX_SOURCE)
#define SIZE_T_MAX      UINT_MAX
#define UQUAD_MAX       ((u_quad_t)0-1)
#define QUAD_MAX        ((quad_t)(UQUAD_MAX >> 1))
#define QUAD_MIN        (-QUAD_MAX-1)
#endif
#endif

#endif /* _RISCV_LIMITS_H_ */
