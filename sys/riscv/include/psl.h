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

#ifndef _RISCV_PSL_H_
#define _RISCV_PSL_H_

#include <machine/machConst.h>

#define IPL_NONE        0
#define IPL_SOFTCLOCK   1
#define IPL_SOFTNET     2
#define IPL_BIO         3
#define IPL_NET         4
#define IPL_TTY         5
#define IPL_IMP         6
#define IPL_CLOCK       7
#define IPL_HIGH        8

#define PSL_LOWIPL      (MSTATUS_MIE | MSTATUS_MPP_M)
#define PSL_USERSET     (MSTATUS_MPIE | MSTATUS_MPP_U)

#define USERMODE(sr)    (((sr) & MSTATUS_MPP_MASK) == MSTATUS_MPP_U)
#define BASEPRI(sr)     (((sr) & MSTATUS_MIE) != 0 && cur_cpl == IPL_NONE)

#ifdef KERNEL
extern volatile int cur_cpl;
extern volatile int softirq_pend;
int  splraise(int new_cpl);
void splx(int old_cpl);

#define spl0()          splx(IPL_NONE)
#define splsoftclock()  splraise(IPL_SOFTCLOCK)
#define splsoftnet()    splraise(IPL_SOFTNET)
#define splbio()        splraise(IPL_BIO)
#define splnet()        splraise(IPL_NET)
#define spltty()        splraise(IPL_TTY)
#define splimp()        splraise(IPL_IMP)
#define splclock()      splraise(IPL_CLOCK)
#define splstatclock()  splraise(IPL_CLOCK)
#define splhigh()       splraise(IPL_HIGH)
#endif

#endif /* _RISCV_PSL_H_ */
