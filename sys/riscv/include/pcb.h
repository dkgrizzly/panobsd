/*
 * Copyright (c) 1988 University of Utah.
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

#ifndef _RISCV_PCB_H_
#define _RISCV_PCB_H_

#include <machine/reg.h>

/*
 * RISC-V process control block
 * pcb_regs[36]: U-mode trapframe (144 bytes)
 * pcb_context[15]: s0..s11, ra, sp, cpl (60 bytes)
 */
struct pcb {
    int     pcb_regs[TF_WORDS]; /* +0   (144 B) */
    int     pcb_context[15];    /* +144 (60 B)  */
    int     pcb_onfault;        /* +204 (4 B)   */
    void   *pcb_segtab;         /* +208 (4 B)   */
};

struct md_coredump {
    long    md_pad[8];
};

#endif /* _RISCV_PCB_H_ */
