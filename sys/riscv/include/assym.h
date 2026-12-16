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

#ifndef _RISCV_ASSYM_H_
#define _RISCV_ASSYM_H_

/* Offsets in struct user (verified by _Static_assert in machdep.c) */
#define U_PCB_REGS      0
#define U_PCB_CONTEXT   144
#define U_PCB_ONFAULT   204
#define U_PCB_SEGTAB    208

#endif /* _RISCV_ASSYM_H_ */
