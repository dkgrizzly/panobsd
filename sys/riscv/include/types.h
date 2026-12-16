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
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.
 */

#ifndef _RISCV_TYPES_H_
#define _RISCV_TYPES_H_

typedef __signed char              int8_t;
typedef unsigned char             uint8_t;
typedef unsigned char            u_int8_t;
typedef short                     int16_t;
typedef unsigned short           uint16_t;
typedef unsigned short          u_int16_t;
typedef int                       int32_t;
typedef unsigned int             uint32_t;
typedef unsigned int            u_int32_t;
typedef long long                 int64_t;
typedef unsigned long long       uint64_t;
typedef unsigned long long      u_int64_t;

typedef int32_t                register_t;
typedef int32_t                  intptr_t;
typedef u_int32_t               uintptr_t;
typedef u_int32_t              u_intptr_t;

#ifndef __riscv_vm_offset_defined
#define __riscv_vm_offset_defined
typedef unsigned long   vm_offset_t;
typedef unsigned long   vm_size_t;
#endif

#endif /* _RISCV_TYPES_H_ */
