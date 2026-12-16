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

#ifndef _RISCV_TRAP_H_
#define _RISCV_TRAP_H_

#define TRAP_ILLEGAL_INSN       2
#define TRAP_BREAKPOINT         3
#define TRAP_LOAD_MISALIGN      4
#define TRAP_STORE_MISALIGN     6
#define TRAP_ECALL_U            8
#define TRAP_INSTR_PAGE_FAULT   12
#define TRAP_LOAD_PAGE_FAULT    13
#define TRAP_STORE_PAGE_FAULT   15
#define TRAP_USER               0x20

#endif /* _RISCV_TRAP_H_ */
