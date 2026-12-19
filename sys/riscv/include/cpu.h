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

#ifndef _RISCV_CPU_H_
#define _RISCV_CPU_H_

#include <machine/machConst.h>
#include <machine/psl.h>

#define COPY_SIGCODE

#define cpu_exec(p)             ((p)->p_md.md_ss_addr = 0)
#define cpu_wait(p)             /* nothing */
#define cpu_setstack(p, ap)     ((p)->p_md.md_regs[SP] = (int)(ap))
#define cpu_set_init_frame(p, fp) /* nothing */
#define BACKTRACE(p)            /* not implemented */

struct clockframe {
    unsigned int pc;
    unsigned int sr;
    int          cpl;
};

#define CLKF_USERMODE(framep)   USERMODE((framep)->sr)
#define CLKF_BASEPRI(framep)    ((framep)->cpl == IPL_NONE)
#define CLKF_PC(framep)         ((framep)->pc)
#define CLKF_INTR(framep)       (0)

#define need_resched()          do { want_resched = 1; aston(); } while (0)
#define need_proftick(p)        do { (p)->p_flag |= P_OWEUPC; aston(); } while (0)
#define signotify(p)            aston()
#define aston()                 (astpending = 1)

extern int astpending;
extern int want_resched;

#define CPU_CONSDEV     1
#define CPU_NLIST       2
#define CPU_BOOTARGS    3
#define CPU_MAXID       4

#define CTL_MACHDEP_NAMES { \
    { 0, 0 }, \
    { "console_device", CTLTYPE_STRUCT }, \
    { "nlist", CTLTYPE_STRUCT }, \
    { "bootargs", CTLTYPE_STRING }, \
}

#ifdef KERNEL
struct intrcnt {
    u_long clock;
    u_long softclock;
    u_long softnet;
    u_long uart;
    u_long audio;
    u_long ether;
};
extern struct intrcnt intrcnt;

#define setsoftclock()          do { softirq_pend |= (1 << IPL_SOFTCLOCK); } while (0)
#define setsoftnet()            do { softirq_pend |= (1 << IPL_SOFTNET); } while (0)

struct proc;
struct user;
struct pcb;
void    cpu_switch(struct proc *p);
void    switch_exit(struct proc *p);
int     savectx(struct pcb *pcb);
int     copykstack(struct user *up);
void    setrunqueue(struct proc *p);
void    remrq(struct proc *p);
void    riscv_bootstrap_tlb(void);
void    mach_init(unsigned bootinfo_phys, unsigned magic);
#endif

#endif /* _RISCV_CPU_H_ */
