/*
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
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

#ifndef _RISCV_PROC_H_
#define _RISCV_PROC_H_

struct mdproc {
    int *md_regs;
    int  md_flags;
    int  md_upte[UPAGES];
    int  md_rval[2];
    int  md_ss_addr;
    int  md_ss_instr;
};

#define MDP_FPUSED      0x0001

#endif /* _RISCV_PROC_H_ */
