/*
 * Copyright (c) 1988 University of Utah.
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
 * Copyright (c) 2014 Serge Vakulenko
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

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/signalvar.h>
#include <sys/kernel.h>
#include <sys/map.h>
#include <sys/proc.h>
#include <sys/buf.h>
#include <sys/reboot.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/callout.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/msgbuf.h>
#include <sys/ioctl.h>
#include <sys/tty.h>
#include <sys/user.h>
#include <sys/exec.h>
#include <sys/mount.h>
#include <sys/syscallargs.h>
#include <sys/sysctl.h>
#ifdef SYSVSHM
#include <sys/shm.h>
#endif

#include <vm/vm_kern.h>

#include <machine/cpu.h>
#include <machine/reg.h>
#include <machine/psl.h>
#include <machine/pte.h>
#include <machine/pmap.h>
#include <machine/machConst.h>
#include <machine/assym.h>
#include <machine/bootinfo.h>

_Static_assert(__builtin_offsetof(struct user, u_pcb.pcb_regs) == U_PCB_REGS,
    "U_PCB_REGS mismatch");
_Static_assert(__builtin_offsetof(struct user, u_pcb.pcb_context) == U_PCB_CONTEXT,
    "U_PCB_CONTEXT mismatch");
_Static_assert(__builtin_offsetof(struct user, u_pcb.pcb_onfault) == U_PCB_ONFAULT,
    "U_PCB_ONFAULT mismatch");
_Static_assert(__builtin_offsetof(struct user, u_pcb.pcb_segtab) == U_PCB_SEGTAB,
    "U_PCB_SEGTAB mismatch");

char machine[] = "riscv";
char cpu_model[] = "Hazard3 RV32IMAC_Zba_Zbb_Zbs";

int     physmem;
int     maxmem;
int     max_tlbpid = 255;
int     astpending;
int     want_resched;
int     boothowto = 0;
int     dumpsize = 0;
long    dumplo = 0;
int     msgbufmapped = 0;

struct  user *proc0paddr;
extern  void *cur_segtab;
extern  vm_offset_t virtual_end;
extern  void pmap_bootstrap __P((vm_offset_t, vm_offset_t));

struct panobsd_bootinfo bootinfo;
int bootinfo_valid = 0;
u_int32_t panobsd_msgbuf_phys   = PANOBSD_MSGBUF_ADDR;
u_int32_t panobsd_warmboot_phys = PANOBSD_WARMBOOT_ADDR;

extern int cpuspeed;
extern int desiredvnodes;
extern int maxfiles;
extern int nmbclusters;

#ifndef BUFPAGES
#define BUFPAGES 0
#endif

#ifdef NBUF
int     nbuf = NBUF;
#else
int     nbuf = 0;
#endif
int     bufpages = BUFPAGES;

vm_map_t buffer_map;
vm_map_t phys_map;

struct sigframe {
    int     sf_signum;
    int     sf_code;
    struct  sigcontext *sf_scp;
    sig_t   sf_handler;
    struct  sigcontext sf_sc;
};

static int
bootargs_uses_non_md_root(const char *args)
{
    const char *p = args;
    if (!p)
        return 0;
    while (*p) {
        if ((p == args || p[-1] == ' ' || p[-1] == '\t') &&
            p[0] == 'r' && p[1] == 'o' && p[2] == 'o' && p[3] == 't' && p[4] == '=') {
            const char *v = p + 5;
            if (v[0] == 'm' && v[1] == 'd')
                return 0;
            return (v[0] != '\0' && v[0] != ' ' && v[0] != '\t');
        }
        p++;
    }
    return 0;
}

void
mach_init(unsigned bootinfo_phys, unsigned magic)
{
    extern char _end[];
    vm_offset_t v;
    vm_offset_t max_phys_end;
    vm_offset_t panoboot_load;
    struct panobsd_bootinfo *bi;
    int is_g1 = PANO_IS_G1();
    int i;

    consinit();

    bi = (struct panobsd_bootinfo *)PHYS_TO_KSEG0(bootinfo_phys);
    if (magic == PANOBSD_BOOTINFO_MAGIC &&
        bi->magic == PANOBSD_BOOTINFO_MAGIC &&
        bi->version == PANOBSD_BOOTINFO_VERSION) {
        bcopy(bi, &bootinfo, sizeof(bootinfo));
        bootinfo_valid = 1;
    } else {
        bzero(&bootinfo, sizeof(bootinfo));
        bootinfo.sys_id   = PANO_SYS_ID;
        bootinfo.mem_base = DRAM_PHYS_BASE;
        bootinfo.mem_size = is_g1 ? 0x02000000u : DRAM_PHYS_SIZE;
    }

    if (bootinfo.sys_id == PANO_SYS_ID_G1)
        is_g1 = 1;

    cpuspeed = is_g1 ? 25 : 50;

    if (bootinfo_valid) {
        panobsd_msgbuf_phys   = bootinfo_phys + 0x1000u;
        panobsd_warmboot_phys = bootinfo_phys + 0x2000u;
    } else {
        panobsd_msgbuf_phys   = is_g1 ? 0x41FF1000u : PANOBSD_MSGBUF_ADDR;
        panobsd_warmboot_phys = is_g1 ? 0x41FF2000u : PANOBSD_WARMBOOT_ADDR;
    }

    if (bootinfo_valid && bootargs_uses_non_md_root(bootinfo.bootargs)) {
        bootinfo.ramdisk_phys = 0;
        bootinfo.ramdisk_size = 0;
    }

    panoboot_load = is_g1 ? 0x41E00000u : PANOBOOT_LOAD_ADDR;
    max_phys_end = panoboot_load;
    if (bootinfo.ramdisk_phys >= DRAM_PHYS_BASE &&
        bootinfo.ramdisk_size > 0 &&
        bootinfo.ramdisk_phys < max_phys_end) {
        max_phys_end = bootinfo.ramdisk_phys;
    }
    if (bootinfo.fb_phys >= DRAM_PHYS_BASE &&
        bootinfo.fb_phys < max_phys_end) {
        max_phys_end = bootinfo.fb_phys;
    }
    if (bootinfo.mem_base == DRAM_PHYS_BASE && bootinfo.mem_size > 0) {
        vm_offset_t mem_top = bootinfo.mem_base + bootinfo.mem_size;
        if (mem_top < max_phys_end)
            max_phys_end = mem_top;
    }

    max_phys_end = riscv_trunc_page(max_phys_end);

    msgbufp = (struct msgbuf *)PHYS_TO_KSEG1(panobsd_msgbuf_phys);
    bzero((caddr_t)msgbufp, sizeof(struct msgbuf));
    msgbufp->msg_magic = MSG_MAGIC;
    msgbufmapped = 1;
    {
        volatile struct panobsd_warmboot *wb =
            (volatile struct panobsd_warmboot *)PHYS_TO_KSEG1(panobsd_warmboot_phys);
        wb->magic = 0;
        wb->flags = 0;
        wb->howto = 0;
        wb->uptime_sec = 0;
        wb->msgbuf_phys = panobsd_msgbuf_phys;
        wb->panic_msg[0] = '\0';
    }

    physmem = btoc(max_phys_end - DRAM_PHYS_BASE);
    maxmem = physmem;

    /* Dynamically scale kernel buffers and limits for 32 MB G1 hardware */
    if (bootinfo.mem_size <= 0x02000000u) {
        maxproc       = 128;
        desiredvnodes = 200;
        maxfiles      = 256;
        ncallout      = 144;
        nbuf          = 128;
        bufpages      = 128;
        nmbclusters   = 128;
    }

    /* Start table allocation immediately after kernel _end in KSEG0 */
    v = riscv_round_page((vm_offset_t)_end);
    {
        vm_offset_t tables_start = v;

#define valloc(name, type, num) \
    (name) = (type *)v; v = (vm_offset_t)((name) + (num))
#define valloclim(name, type, num, lim) \
    (name) = (type *)v; v = (vm_offset_t)((lim) = ((name) + (num)))

        valloclim(callout, struct callout, ncallout, callfree);
        valloc(swapmap, struct map, nswapmap = maxproc * 2);
#ifdef SYSVSHM
        valloc(shmsegs, struct shmid_ds, shminfo.shmmni);
#endif
        if (nswbuf == 0)
            nswbuf = 8;
        valloc(swbuf, struct buf, nswbuf);
        if (nbuf == 0)
            nbuf = 32;
        if (bufpages == 0)
            bufpages = nbuf;
        valloc(buf, struct buf, nbuf);
        bzero((caddr_t)tables_start, v - tables_start);
    }

    /*proc0 u-area right after static kernel tables */
    v = riscv_round_page(v);
    proc0paddr = (struct user *)v;
    v += UPAGES * NBPG;
    bzero((caddr_t)proc0paddr, UPAGES * NBPG);

    proc0.p_addr = proc0paddr;
    proc0.p_md.md_regs = (int *)(UADDR + U_PCB_REGS);
    proc0paddr->u_pcb.pcb_segtab = NULL;

    for (i = 0; i < UPAGES; i++) {
        vm_offset_t u_pa = KSEG0_TO_PHYS((vm_offset_t)proc0paddr + i * NBPG);
        unsigned pte = PG_PFNUM(u_pa) | PG_C | PG_W | PG_R | PG_D | PG_V;
        proc0.p_md.md_upte[i] = pte;
        tlb_write_wired(i, (UADDR + i * NBPG) | 1u, pte);
    }
    asm volatile ("csrw %0, %1" : : "i"(CSR_MTLB_WIRED), "r"(MTLB_WIRED_COUNT));
    cur_segtab = NULL;
    tlb_set_asid(1);

    pmap_bootstrap(v, max_phys_end);

    proc0paddr = (struct user *)UADDR;
    proc0.p_addr = proc0paddr;
    curproc = &proc0;
}

void
initcpu(void)
{
    cur_cpl = IPL_NONE;
    PANO_IRQ_ENABLE |= PANO_IRQ_UART_RX;
    asm volatile ("csrw mie, %0" : : "r"(MIE_MTIE | MIE_MEIE));
    asm volatile ("csrsi mstatus, %0" : : "i"(MSTATUS_MIE));
}

void
cpu_startup(void)
{
    unsigned i;
    int base, residual;
    vm_offset_t minaddr, maxaddr;
    vm_size_t size;

    printf("%s", version);
    printf("cpu: %s at %d MHz (%s)\n", cpu_model, cpuspeed,
        PANO_IS_G1() ? "Panologic G1" : "Panologic G2B");
    printf("real mem = %d kbytes\n", ctob(physmem) >> 10);

    size = MAXBSIZE * nbuf;
    buffer_map = kmem_suballoc(kernel_map, (vm_offset_t *)&buffers,
        &maxaddr, size, TRUE);
    minaddr = (vm_offset_t)buffers;
    if (vm_map_find(buffer_map, vm_object_allocate(size), (vm_offset_t)0,
        &minaddr, size, FALSE) != KERN_SUCCESS)
        panic("startup: cannot allocate buffers");

    base = bufpages / nbuf;
    residual = bufpages % nbuf;
    for (i = 0; i < (unsigned)nbuf; i++) {
        vm_size_t curbufsize;
        vm_offset_t curbuf;

        curbuf = (vm_offset_t)buffers + i * MAXBSIZE;
        curbufsize = CLBYTES * ((int)i < residual ? base + 1 : base);
        vm_map_pageable(buffer_map, curbuf, curbuf + curbufsize, FALSE);
        vm_map_simplify(buffer_map, curbuf);
    }

    phys_map = kmem_suballoc(kernel_map, &minaddr, &maxaddr, VM_PHYS_SIZE, TRUE);

    mclrefcnt = (char *)malloc(nmbclusters + CLBYTES / MCLBYTES, M_MBUF, M_NOWAIT);
    bzero(mclrefcnt, nmbclusters + CLBYTES / MCLBYTES);
    mb_map = kmem_suballoc(kernel_map, (vm_offset_t *)&mbutl, &maxaddr,
        (vm_size_t)nmbclusters * MCLBYTES, FALSE);

    callfree = callout;
    for (i = 1; i < (unsigned)ncallout; i++)
        callout[i - 1].c_next = &callout[i];
    callout[ncallout - 1].c_next = NULL;

    printf("avail mem = %d kbytes\n", ptoa(cnt.v_free_count) >> 10);
    printf("using %d buffers containing %d bytes of memory\n",
        nbuf, bufpages * CLBYTES);

    initcpu();
    bufinit();
    configure();
}

void
setregs(struct proc *p, u_long entry)
{
    int sp = p->p_md.md_regs[SP];

    bzero((caddr_t)p->p_md.md_regs, TF_BYTES);
    p->p_md.md_regs[SP] = sp;
    p->p_md.md_regs[PC] = entry & ~1u;
    p->p_md.md_regs[SR] = PSL_USERSET;
    p->p_md.md_flags = 0;
}

void
sendsig(sig_t catcher, int sig, int mask, u_long code)
{
    struct proc *p = curproc;
    struct sigframe *fp;
    int *regs = p->p_md.md_regs;
    struct sigacts *psp = p->p_sigacts;
    int oonstack, fsize;
    struct sigcontext ksc;
    extern char sigcode[], esigcode[];

    oonstack = psp->ps_sigstk.ss_flags & SA_ONSTACK;
    fsize = sizeof(struct sigframe);

    if ((psp->ps_flags & SAS_ALTSTACK) &&
        !(psp->ps_sigstk.ss_flags & SA_ONSTACK) &&
        (psp->ps_sigonstack & sigmask(sig))) {
        fp = (struct sigframe *)(((u_long)psp->ps_sigstk.ss_base +
            psp->ps_sigstk.ss_size - fsize) & ~15ul);
        psp->ps_sigstk.ss_flags |= SA_ONSTACK;
    } else {
        fp = (struct sigframe *)(((u_long)regs[SP] - fsize) & ~15ul);
    }

    if ((unsigned)fp <= USRSTACK - ctob(p->p_vmspace->vm_ssize))
        (void)grow(p, (unsigned)fp);

    bzero(&ksc, sizeof(ksc));
    ksc.sc_onstack = oonstack;
    ksc.sc_mask = mask;
    ksc.sc_pc = regs[PC];
    ksc.sc_regs[0] = 0xACEDBADE;
    bcopy(&regs[1], &ksc.sc_regs[1], 31 * sizeof(int));

    if (copyout(&ksc, &fp->sf_sc, sizeof(ksc))) {
        SIGACTION(p, SIGILL) = SIG_DFL;
        sig = sigmask(SIGILL);
        p->p_sigignore &= ~sig;
        p->p_sigcatch &= ~sig;
        p->p_sigmask &= ~sig;
        psignal(p, SIGILL);
        return;
    }

    regs[A0] = sig;
    regs[A1] = code;
    regs[A2] = (int)&fp->sf_sc;
    regs[A3] = (int)catcher;
    regs[PC] = (int)catcher;
    regs[SP] = (int)fp;
    regs[RA] = (int)PS_STRINGS - (esigcode - sigcode);
}

int
sigreturn(struct proc *p, struct sigreturn_args *uap, register_t *retval)
{
    struct sigcontext *scp = SCARG(uap, sigcntxp);
    int *regs = p->p_md.md_regs;
    struct sigcontext ksc;
    int error;

    error = copyin(scp, &ksc, sizeof(ksc));
    if (error || ksc.sc_regs[0] != (int)0xACEDBADE)
        return EINVAL;

    if (ksc.sc_onstack & 1)
        p->p_sigacts->ps_sigstk.ss_flags |= SA_ONSTACK;
    else
        p->p_sigacts->ps_sigstk.ss_flags &= ~SA_ONSTACK;

    p->p_sigmask = ksc.sc_mask & ~sigcantmask;
    regs[PC] = ksc.sc_pc;
    bcopy(&ksc.sc_regs[1], &regs[1], 31 * sizeof(int));
    return EJUSTRETURN;
}

int waittime = -1;

void
boot(int howto)
{
    struct proc *p = curproc;

    if (p)
        savectx(&p->p_addr->u_pcb);

    boothowto = howto;
    if (panicstr == 0 && !(howto & RB_NOSYNC) && waittime < 0) {
        waittime = 0;
        spl0();
        printf("syncing disks... ");
        vnode_pager_umount(NULL);
        sync(p, NULL, NULL);
        vfs_unmountall();
        printf("done\n");
        resettodr();
    }

    splhigh();
    if (!(howto & RB_HALT)) {
        if (panicstr != 0) {
            int sec;
            printf("\nPanic: holding 20s before reboot...\n");
            for (sec = 0; sec < 20; sec++) {
                u_int32_t t0 = PANO_TIME_US_LO;
                while ((u_int32_t)(PANO_TIME_US_LO - t0) < 1000000u)
                    ;
            }
        }
        {
            volatile struct panobsd_warmboot *wb =
                (volatile struct panobsd_warmboot *)PHYS_TO_KSEG1(panobsd_warmboot_phys);
            int idx;

            wb->flags = panicstr ? PANOBSD_WARM_F_PANIC : PANOBSD_WARM_F_REBOOT;
            wb->howto = (u_int32_t)howto;
            wb->uptime_sec = (u_int32_t)mono_time.tv_sec;
            wb->msgbuf_phys = panobsd_msgbuf_phys;
            if (panicstr) {
                for (idx = 0; idx < (int)sizeof(wb->panic_msg) - 1 && panicstr[idx] != '\0'; idx++)
                    wb->panic_msg[idx] = panicstr[idx];
                wb->panic_msg[idx] = '\0';
            } else {
                wb->panic_msg[0] = '\0';
            }
            wb->magic = PANOBSD_WARMBOOT_MAGIC;
        }
        printf("rebooting...\n");
        PANO_SOFT_RESET = PANO_SOFT_RESET_MAGIC;
    }
    printf("halted\n");
    for (;;)
        asm volatile ("wfi");
}

void
dumpconf(void)
{
    dumpsize = physmem;
    dumplo = 0;
}

void
microtime(struct timeval *tvp)
{
    int s = splhigh();
    *tvp = time;
    splx(s);
}

#ifndef _SYS_SYSMACROS_H
/* Provided here if needed by MI code referencing sigreturn args */
#endif
