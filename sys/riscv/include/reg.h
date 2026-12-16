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

#ifndef _RISCV_REG_H_
#define _RISCV_REG_H_

/* Trapframe slots inside u_pcb.pcb_regs[36] */
#define TF_ZERO         0
#define TF_RA           1
#define TF_SP           2
#define TF_GP           3
#define TF_TP           4
#define TF_T0           5
#define TF_T1           6
#define TF_T2           7
#define TF_S0           8
#define TF_S1           9
#define TF_A0           10
#define TF_A1           11
#define TF_A2           12
#define TF_A3           13
#define TF_A4           14
#define TF_A5           15
#define TF_A6           16
#define TF_A7           17
#define TF_S2           18
#define TF_S3           19
#define TF_S4           20
#define TF_S5           21
#define TF_S6           22
#define TF_S7           23
#define TF_S8           24
#define TF_S9           25
#define TF_S10          26
#define TF_S11          27
#define TF_T3           28
#define TF_T4           29
#define TF_T5           30
#define TF_T6           31
#define TF_PC           32
#define TF_MSTATUS      33
#define TF_MCAUSE       34
#define TF_MTVAL        35
#define TF_WORDS        36
#define TF_BYTES        (TF_WORDS * 4)

/* Short register slot aliases used by MI code */
#define PC              TF_PC
#define SP              TF_SP
#define RA              TF_RA
#define A0              TF_A0
#define A1              TF_A1
#define A2              TF_A2
#define A3              TF_A3
#define A7              TF_A7
#define T0              TF_T0
#define SR              TF_MSTATUS

#ifndef LOCORE
struct reg {
    int r_regs[36];
};

struct fpreg {
    int r_fpregs[33];
};
#endif

#endif /* _RISCV_REG_H_ */
