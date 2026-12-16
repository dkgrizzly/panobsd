/*
 * Copyright (c) 1987, 1991, 1993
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

#ifndef _RISCV_ENDIAN_H_
#define _RISCV_ENDIAN_H_

#define _QUAD_HIGHWORD  1
#define _QUAD_LOWWORD   0

#ifndef _POSIX_SOURCE
#define LITTLE_ENDIAN   1234
#define BIG_ENDIAN      4321
#define PDP_ENDIAN      3412
#define BYTE_ORDER      LITTLE_ENDIAN

#include <sys/cdefs.h>

#define __bswap32__(x) ({ unsigned __v = (unsigned)(x); \
    ((__v >> 24) | ((__v & 0x00ff0000u) >> 8) | ((__v & 0x0000ff00u) << 8) | (__v << 24)); })

#define __bswap16__(x) ({ unsigned short __v = (unsigned short)(x); \
    (unsigned short)((__v >> 8) | (__v << 8)); })

#define ntohl(x)        __bswap32__(x)
#define ntohs(x)        __bswap16__(x)
#define htonl(x)        __bswap32__(x)
#define htons(x)        __bswap16__(x)

#define NTOHL(x)        ((x) = ntohl((u_long)(x)))
#define NTOHS(x)        ((x) = ntohs((u_short)(x)))
#define HTONL(x)        ((x) = htonl((u_long)(x)))
#define HTONS(x)        ((x) = htons((u_short)(x)))
#endif /* !_POSIX_SOURCE */

#endif /* _RISCV_ENDIAN_H_ */
