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
#include <sys/proc.h>
#include <sys/kernel.h>
#include <sys/signalvar.h>
#include <sys/syscall.h>
#include <sys/user.h>
#include <sys/buf.h>
#include <sys/wait.h>
#ifdef KTRACE
#include <sys/ktrace.h>
#endif
#ifdef INET
#include <net/netisr.h>
#endif

#include <vm/vm.h>
#include <vm/vm_kern.h>
#include <vm/vm_page.h>

#include <machine/trap.h>
#include <machine/machConst.h>
#include <machine/pte.h>
#include <machine/cpu.h>
#include <machine/reg.h>
#include <machine/psl.h>
#include <machine/pmap.h>

volatile int cur_cpl = IPL_HIGH;
volatile int softirq_pend = 0;
struct intrcnt intrcnt;

extern u_int tlbpid_gen;
extern int   cpu_switch_resume __P((struct pcb *, unsigned, unsigned, void *, unsigned));
extern void  uart_pano_intr __P((int));
extern void  audio_pano_intr __P((int));
extern void  if_pano_intr __P((int));

static inline u_int64_t
read_time_us64(void)
{
    u_int32_t hi1, lo, hi2;
    do {
        hi1 = PANO_TIME_US_HI;
        lo  = PANO_TIME_US_LO;
        hi2 = PANO_TIME_US_HI;
    } while (hi1 != hi2);
    return ((u_int64_t)hi1 << 32) | lo;
}

static inline void
write_mtimecmp64(u_int64_t next)
{
    PANO_MTIMECMP_HI = 0xFFFFFFFFu;
    PANO_MTIMECMP_LO = (u_int32_t)next;
    PANO_MTIMECMP_HI = (u_int32_t)(next >> 32);
}

static inline unsigned
irq_save_disable(void)
{
    unsigned mstatus;
    asm volatile ("csrrci %0, mstatus, %1" : "=r"(mstatus) : "i"(MSTATUS_MIE));
    return mstatus;
}

static inline void
irq_restore(unsigned mstatus)
{
    asm volatile ("csrw mstatus, %0" : : "r"(mstatus));
}

static inline void
irq_enable(void)
{
    asm volatile ("csrsi mstatus, %0" : : "i"(MSTATUS_MIE));
}

static void
apply_hw_ipl(int cpl)
{
    unsigned mie_val = 0;

    if (cpl < IPL_CLOCK)
        mie_val |= MIE_MTIE;
    if (cpl < IPL_NET)
        mie_val |= MIE_MEIE;
    asm volatile ("csrw mie, %0" : : "r"(mie_val));
}

static void
dispatch_softirqs(void)
{
    int orig_cpl = cur_cpl;

    for (;;) {
        unsigned flags = irq_save_disable();
        if (orig_cpl < IPL_SOFTNET && (softirq_pend & (1 << IPL_SOFTNET))) {
            softirq_pend &= ~(1 << IPL_SOFTNET);
            cur_cpl = IPL_SOFTNET;
            apply_hw_ipl(cur_cpl);
            irq_enable();
            intrcnt.softnet++;
#ifdef INET
            if (netisr & (1 << NETISR_ARP)) {
                netisr &= ~(1 << NETISR_ARP);
                arpintr();
            }
            if (netisr & (1 << NETISR_IP)) {
                netisr &= ~(1 << NETISR_IP);
                ipintr();
            }
#endif
            irq_save_disable();
            cur_cpl = orig_cpl;
            apply_hw_ipl(orig_cpl);
            irq_restore(flags);
            continue;
        }
        if (orig_cpl < IPL_SOFTCLOCK && (softirq_pend & (1 << IPL_SOFTCLOCK))) {
            softirq_pend &= ~(1 << IPL_SOFTCLOCK);
            cur_cpl = IPL_SOFTCLOCK;
            apply_hw_ipl(cur_cpl);
            irq_enable();
            cnt.v_soft++;
            intrcnt.softclock++;
            softclock();
            irq_save_disable();
            cur_cpl = orig_cpl;
            apply_hw_ipl(orig_cpl);
            irq_restore(flags);
            continue;
        }
        cur_cpl = orig_cpl;
        apply_hw_ipl(orig_cpl);
        irq_restore(flags);
        break;
    }
}

int
splraise(int new_cpl)
{
    unsigned flags = irq_save_disable();
    int old = cur_cpl;
    if (new_cpl > old) {
        cur_cpl = new_cpl;
        apply_hw_ipl(new_cpl);
    }
    irq_restore(flags);
    return old;
}

void
splx(int old_cpl)
{
    unsigned flags = irq_save_disable();
    cur_cpl = old_cpl;
    apply_hw_ipl(old_cpl);
    irq_restore(flags);

    if (old_cpl < IPL_SOFTNET && softirq_pend) {
        int saved = old_cpl;
        dispatch_softirqs();
        flags = irq_save_disable();
        cur_cpl = saved;
        apply_hw_ipl(saved);
        if (saved == IPL_NONE)
            irq_enable();
        else
            irq_restore(flags);
    } else if (old_cpl == IPL_NONE) {
        irq_enable();
    }
}

/*
 * Run queue primitives (NQS == 32 queues indexed by p_priority >> 2).
 */
void
setrunqueue(struct proc *p)
{
    struct prochd *qp;
    struct proc *prev;
    int q;

#ifdef DIAGNOSTIC
    if (p->p_back != NULL)
        panic("setrunqueue");
#endif
    q = (unsigned char)p->p_priority >> 2;
    whichqs |= (1 << q);
    qp = &qs[q];
    prev = qp->ph_rlink;
    p->p_forw = (struct proc *)qp;
    p->p_back = prev;
    prev->p_forw = p;
    qp->ph_rlink = p;
}

void
remrq(struct proc *p)
{
    int q = (unsigned char)p->p_priority >> 2;
    struct prochd *qp = &qs[q];

#ifdef DIAGNOSTIC
    if (!(whichqs & (1 << q)) || p->p_back == NULL)
        panic("remrq");
#endif
    p->p_back->p_forw = p->p_forw;
    p->p_forw->p_back = p->p_back;
    if (qp->ph_link == (struct proc *)qp)
        whichqs &= ~(1 << q);
    p->p_back = NULL;
}

static struct proc *
pick_next_proc(void)
{
    struct proc *p;
    int q;

    while (whichqs == 0) {
        curproc = NULL;
        cur_cpl = IPL_NONE;
        apply_hw_ipl(IPL_NONE);
        irq_enable();
        asm volatile ("wfi");
        irq_save_disable();
        if (softirq_pend)
            dispatch_softirqs();
    }
    irq_save_disable();
    q = ffs(whichqs) - 1;
    p = qs[q].ph_link;
    remrq(p);
    want_resched = 0;
    return p;
}

void
cpu_switch(struct proc *p)
{
    struct proc *newp;
    struct pcb *old_pcb = p ? &p->p_addr->u_pcb : NULL;

    irq_save_disable();
    newp = pick_next_proc();
    if (newp == p) {
        curproc = newp;
        curpriority = newp->p_priority;
        return;
    }
    curproc = newp;
    curpriority = newp->p_priority;
    pmap_alloc_tlbpid(&newp->p_vmspace->vm_pmap);
    cpu_switch_resume(old_pcb,
        newp->p_md.md_upte[0],
        newp->p_md.md_upte[1],
        (void *)newp->p_vmspace->vm_pmap.pm_segtab,
        (unsigned)newp->p_vmspace->vm_pmap.pm_tlbpid);
}

void
switch_exit_c(void)
{
    struct proc *newp;

    irq_save_disable();
    newp = pick_next_proc();
    curproc = newp;
    curpriority = newp->p_priority;
    pmap_alloc_tlbpid(&newp->p_vmspace->vm_pmap);
    cpu_switch_resume(NULL,
        newp->p_md.md_upte[0],
        newp->p_md.md_upte[1],
        (void *)newp->p_vmspace->vm_pmap.pm_segtab,
        (unsigned)newp->p_vmspace->vm_pmap.pm_tlbpid);
    panic("switch_exit returned");
}

/*
 * Translate a user virtual address cleanly in M-mode without MPRV.
 * Resolves demand pages via vm_fault() and sets dirty bit on writes.
 */
static int
uaccess_translate(vm_offset_t uva, vm_prot_t prot, vm_offset_t *pa_out)
{
    struct proc *p = curproc;
    struct vmspace *vm;
    pmap_t pmap;
    pt_entry_t *pte;
    unsigned entry;
    vm_offset_t va;
    int rv;

    if (p == NULL || (vm = p->p_vmspace) == NULL)
        return EFAULT;
    if (uva >= VM_MAXUSER_ADDRESS)
        return EFAULT;

    pmap = &vm->vm_pmap;
    va = trunc_page(uva);

    pte = pmap_segmap(pmap, va);
    if (pte)
        pte += (va >> PGSHIFT) & (NPTEPG - 1);
    entry = pte ? pte->pt_entry : 0;

    if (!(entry & PG_V) ||
        ((prot & VM_PROT_WRITE) && !(entry & PG_W))) {
        rv = vm_fault(&vm->vm_map, va, prot, FALSE);
        if ((caddr_t)va >= vm->vm_maxsaddr && rv == KERN_SUCCESS) {
            unsigned nss = clrnd(btoc(USRSTACK - (unsigned)va));
            if (nss > vm->vm_ssize)
                vm->vm_ssize = nss;
        }
        if (rv != KERN_SUCCESS)
            return EFAULT;
        pte = pmap_segmap(pmap, va);
        if (!pte)
            return EFAULT;
        pte += (va >> PGSHIFT) & (NPTEPG - 1);
        entry = pte->pt_entry;
        if (!(entry & PG_V))
            return EFAULT;
    }

    if (prot & VM_PROT_WRITE) {
        if (!(entry & PG_W))
            return EFAULT;
        if (!(entry & PG_D)) {
            vm_offset_t pa_pg = PG_FRAME(entry);
            pmap_attributes[atop(pa_pg - DRAM_PHYS_BASE)] |= PMAP_ATTR_MOD;
            if (IS_VM_PHYSADDR(pa_pg))
                PHYS_TO_VM_PAGE(pa_pg)->flags &= ~PG_CLEAN;
            entry |= PG_D;
            pte->pt_entry = entry;
            if (pmap->pm_tlbgen == tlbpid_gen)
                tlb_update(va | pmap->pm_tlbpid, entry);
        }
    }

    *pa_out = PG_FRAME(entry) | (uva & PGOFSET);
    return 0;
}

int
copyin(void *udaddr, void *kaddr, u_int len)
{
    vm_offset_t uva = (vm_offset_t)udaddr;
    char *dst = (char *)kaddr;

    while (len > 0) {
        vm_offset_t pa;
        u_int chunk = NBPG - (uva & PGOFSET);
        if (chunk > len)
            chunk = len;
        if (uaccess_translate(uva, VM_PROT_READ, &pa))
            return EFAULT;
        bcopy((void *)PHYS_TO_KSEG0(pa), dst, chunk);
        uva += chunk;
        dst += chunk;
        len -= chunk;
    }
    return 0;
}

int
copyout(void *kaddr, void *udaddr, u_int len)
{
    vm_offset_t uva = (vm_offset_t)udaddr;
    const char *src = (const char *)kaddr;

    while (len > 0) {
        vm_offset_t pa;
        u_int chunk = NBPG - (uva & PGOFSET);
        if (chunk > len)
            chunk = len;
        if (uaccess_translate(uva, VM_PROT_WRITE, &pa))
            return EFAULT;
        bcopy(src, (void *)PHYS_TO_KSEG0(pa), chunk);
        uva += chunk;
        src += chunk;
        len -= chunk;
    }
    return 0;
}

int
copystr(void *kfaddr, void *kdaddr, u_int maxlen, u_int *lencopied)
{
    const char *src = (const char *)kfaddr;
    char *dst = (char *)kdaddr;
    u_int n = 0;

    while (n < maxlen) {
        char c = *src++;
        *dst++ = c;
        n++;
        if (c == '\0') {
            if (lencopied)
                *lencopied = n;
            return 0;
        }
    }
    if (lencopied)
        *lencopied = n;
    return ENAMETOOLONG;
}

int
copyinstr(void *udaddr, void *kaddr, u_int maxlen, u_int *lencopied)
{
    vm_offset_t uva = (vm_offset_t)udaddr;
    char *dst = (char *)kaddr;
    u_int n = 0;

    while (n < maxlen) {
        vm_offset_t pa;
        u_int chunk = NBPG - (uva & PGOFSET);
        const char *src;
        u_int i;

        if (chunk > maxlen - n)
            chunk = maxlen - n;
        if (uaccess_translate(uva, VM_PROT_READ, &pa)) {
            if (lencopied)
                *lencopied = n;
            return EFAULT;
        }
        src = (const char *)PHYS_TO_KSEG0(pa);
        for (i = 0; i < chunk; i++) {
            char c = src[i];
            dst[n++] = c;
            if (c == '\0') {
                if (lencopied)
                    *lencopied = n;
                return 0;
            }
        }
        uva += chunk;
    }
    if (lencopied)
        *lencopied = n;
    return ENAMETOOLONG;
}

int
copyoutstr(void *kaddr, void *udaddr, u_int maxlen, u_int *lencopied)
{
    const char *src = (const char *)kaddr;
    vm_offset_t uva = (vm_offset_t)udaddr;
    u_int n = 0;

    while (n < maxlen) {
        vm_offset_t pa;
        u_int chunk = NBPG - (uva & PGOFSET);
        char *dst;
        u_int i;

        if (chunk > maxlen - n)
            chunk = maxlen - n;
        if (uaccess_translate(uva, VM_PROT_WRITE, &pa)) {
            if (lencopied)
                *lencopied = n;
            return EFAULT;
        }
        dst = (char *)PHYS_TO_KSEG0(pa);
        for (i = 0; i < chunk; i++) {
            char c = src[n];
            dst[i] = c;
            n++;
            if (c == '\0') {
                if (lencopied)
                    *lencopied = n;
                return 0;
            }
        }
        uva += chunk;
    }
    if (lencopied)
        *lencopied = n;
    return ENAMETOOLONG;
}

int
fuword(void *uaddr)
{
    int val;
    if ((vm_offset_t)uaddr & 3)
        return -1;
    if (copyin(uaddr, &val, sizeof(val)))
        return -1;
    return val;
}

int
fuiword(void *uaddr)
{
    return fuword(uaddr);
}

int
suword(void *uaddr, int x)
{
    if ((vm_offset_t)uaddr & 3)
        return -1;
    if (copyout(&x, uaddr, sizeof(x)))
        return -1;
    return 0;
}

int
suiword(void *uaddr, int x)
{
    int rv = suword(uaddr, x);
    if (rv == 0)
        tlb_flush_icache();
    return rv;
}

int
fubyte(void *uaddr)
{
    unsigned char b;
    if (copyin(uaddr, &b, 1))
        return -1;
    return b;
}

int
subyte(void *uaddr, int x)
{
    unsigned char b = (unsigned char)x;
    if (copyout(&b, uaddr, 1))
        return -1;
    return 0;
}

int
suibyte(void *uaddr, int x)
{
    int rv = subyte(uaddr, x);
    if (rv == 0)
        tlb_flush_icache();
    return rv;
}

int
fuswintr(caddr_t uaddr)
{
    return -1;
}

int
suswintr(caddr_t uaddr, int x)
{
    return -1;
}

int
badaddr(caddr_t addr, int size)
{
    return 0;
}

static void
userret(struct proc *p, int *tf, u_quad_t sticks)
{
    int sig;

    while ((sig = CURSIG(p)) != 0)
        postsig(sig);

    p->p_priority = p->p_usrpri;

    if (want_resched) {
        int s = splstatclock();
        setrunqueue(p);
        p->p_stats->p_ru.ru_nivcsw++;
        mi_switch();
        splx(s);
        while ((sig = CURSIG(p)) != 0)
            postsig(sig);
    }

    if (p->p_flag & P_OWEUPC) {
        p->p_flag &= ~P_OWEUPC;
        ADDUPROF(p);
    }

    astpending = 0;
    curpriority = p->p_priority;
    spl0();
}

static void
handle_syscall(struct proc *p, int *tf)
{
    struct sysent *callp;
    unsigned int code = (unsigned int)tf[TF_A7];
    int rval[2];
    struct {
        int i[8];
    } args;
    int error = 0;

    cnt.v_syscall++;
    tf[TF_PC] += 4;

    if (code == SYS_syscall || code == SYS___syscall) {
        int shift = (code == SYS___syscall) ? 2 : 1;
        int nreg = 8 - shift;
        int regargs[8];
        int j;

        regargs[0] = tf[TF_A0];
        regargs[1] = tf[TF_A1];
        regargs[2] = tf[TF_A2];
        regargs[3] = tf[TF_A3];
        regargs[4] = tf[TF_A4];
        regargs[5] = tf[TF_A5];
        regargs[6] = tf[TF_A6];
        regargs[7] = tf[TF_T1];

        code = (unsigned int)tf[TF_A0];
        callp = (code >= (unsigned)nsysent) ? &sysent[SYS_syscall] : &sysent[code];
        for (j = 0; j < nreg; j++)
            args.i[j] = regargs[shift + j];
        if (callp->sy_argsize > nreg * (int)sizeof(int)) {
            int rem = callp->sy_argsize - nreg * (int)sizeof(int);
            if (rem > (8 - nreg) * (int)sizeof(int))
                rem = (8 - nreg) * (int)sizeof(int);
            error = copyin((void *)tf[TF_SP], &args.i[nreg], (u_int)rem);
        }
    } else {
        callp = (code >= (unsigned)nsysent) ? &sysent[SYS_syscall] : &sysent[code];
        args.i[0] = tf[TF_A0];
        args.i[1] = tf[TF_A1];
        args.i[2] = tf[TF_A2];
        args.i[3] = tf[TF_A3];
        args.i[4] = tf[TF_A4];
        args.i[5] = tf[TF_A5];
        args.i[6] = tf[TF_A6];
        if (callp->sy_argsize > 7 * (int)sizeof(int)) {
            error = copyin((void *)tf[TF_SP], &args.i[7], sizeof(int));
        }
    }

    if (error) {
        tf[TF_A0] = error;
        tf[TF_T0] = 1;
        return;
    }

#ifdef KTRACE
    if (KTRPOINT(p, KTR_SYSCALL))
        ktrsyscall(p->p_tracep, code, callp->sy_argsize, args.i);
#endif

    rval[0] = 0;
    rval[1] = tf[TF_A1];

    error = (*callp->sy_call)(p, &args, rval);

    p = curproc;
    tf = p->p_md.md_regs;

    switch (error) {
    case 0:
        tf[TF_A0] = rval[0];
        tf[TF_A1] = rval[1];
        tf[TF_T0] = 0;
        break;
    case ERESTART:
        tf[TF_PC] -= 4;
        break;
    case EJUSTRETURN:
        break;
    default:
        tf[TF_A0] = error;
        tf[TF_T0] = 1;
        break;
    }

#ifdef KTRACE
    if (KTRPOINT(p, KTR_SYSRET))
        ktrsysret(p->p_tracep, code, error, rval[0]);
#endif
}

static void
handle_timer_irq(int *tf, int from_user)
{
    u_int64_t next;
    struct clockframe cf;

    next = read_time_us64() + (1000000u / hz);
    write_mtimecmp64(next);

    cnt.v_intr++;
    intrcnt.clock++;
    cf.pc = (unsigned)tf[TF_PC];
    cf.sr = (unsigned)tf[TF_MSTATUS];
    cf.cpl = from_user ? IPL_NONE : cur_cpl;
    hardclock(&cf);
}

static void
handle_ext_irq(void)
{
    unsigned pending = PANO_IRQ_PENDING & PANO_IRQ_ENABLE;
    cnt.v_intr++;

    if (pending & PANO_IRQ_AUD) {
        intrcnt.audio++;
        audio_pano_intr(0);
    }
    if (pending & PANO_IRQ_UART_RX) {
        intrcnt.uart++;
        uart_pano_intr(0);
    }
    if (pending & PANO_IRQ_ETH) {
        intrcnt.ether++;
        if_pano_intr(0);
    }
}

void
riscv_trap(int *tf, int from_user)
{
    unsigned mcause = (unsigned)tf[TF_MCAUSE];
    unsigned mtval = (unsigned)tf[TF_MTVAL];
    unsigned pc = (unsigned)tf[TF_PC];
    unsigned tlb_status;
    struct proc *p = curproc;
    u_quad_t sticks = 0;
    vm_prot_t ftype;

    if (mcause & MCAUSE_INT_BIT) {
        int saved_cpl = cur_cpl;
        if (mcause == MCAUSE_IRQ_TIMER) {
            cur_cpl = IPL_CLOCK;
            apply_hw_ipl(IPL_CLOCK);
            handle_timer_irq(tf, from_user);
        } else if (mcause == MCAUSE_IRQ_EXT) {
            cur_cpl = IPL_IMP;
            apply_hw_ipl(IPL_IMP);
            handle_ext_irq();
        }
        cur_cpl = saved_cpl;
        apply_hw_ipl(saved_cpl);
        if (softirq_pend && saved_cpl < IPL_SOFTNET)
            dispatch_softirqs();
        if (from_user && curproc)
            userret(curproc, tf, 0);
        return;
    }

    if (from_user && p)
        sticks = p->p_sticks;

    if (from_user && mcause == MCAUSE_ECALL_U) {
        spl0();
        handle_syscall(p, tf);
        userret(curproc, tf, sticks);
        return;
    }

    if (mcause == MCAUSE_INSTR_PAGE_FAULT ||
        mcause == MCAUSE_LOAD_PAGE_FAULT ||
        mcause == MCAUSE_STORE_PAGE_FAULT) {
        asm volatile ("csrr %0, %1" : "=r"(tlb_status) : "i"(CSR_MTLB_STATUS));
        cnt.v_trap++;

        ftype = (mcause == MCAUSE_STORE_PAGE_FAULT) ? VM_PROT_WRITE :
                (mcause == MCAUSE_INSTR_PAGE_FAULT) ? VM_PROT_EXECUTE : VM_PROT_READ;

        if ((tlb_status & 0x0F) == MTLB_REASON_MOD && mtval < VM_MAXUSER_ADDRESS && p) {
            pt_entry_t *pte = pmap_segmap(&p->p_vmspace->vm_pmap, mtval);
            if (pte) {
                pte += (mtval >> PGSHIFT) & (NPTEPG - 1);
                if ((pte->pt_entry & (PG_V | PG_W)) == (PG_V | PG_W)) {
                    vm_offset_t pa = PG_FRAME(pte->pt_entry);
                    pmap_attributes[atop(pa - DRAM_PHYS_BASE)] |= PMAP_ATTR_MOD;
                    if (IS_VM_PHYSADDR(pa))
                        PHYS_TO_VM_PAGE(pa)->flags &= ~PG_CLEAN;
                    pte->pt_entry |= PG_D;
                    tlb_update((mtval & ~PGOFSET) | p->p_vmspace->vm_pmap.pm_tlbpid,
                        pte->pt_entry);
                    if (from_user)
                        userret(p, tf, sticks);
                    return;
                }
            }
        }

        if (!from_user && mtval >= VM_MIN_KERNEL_ADDRESS) {
            int rv = vm_fault(kernel_map, trunc_page(mtval), ftype, FALSE);
            if (rv == KERN_SUCCESS)
                return;
            if (((struct pcb *)UADDR)->pcb_onfault) {
                tf[TF_PC] = ((struct pcb *)UADDR)->pcb_onfault;
                ((struct pcb *)UADDR)->pcb_onfault = 0;
                return;
            }
            panic("kernel page fault mcause=%x pc=%x va=%x tlb=%x",
                mcause, pc, mtval, tlb_status);
        }

        if (from_user && p) {
            struct vmspace *vm = p->p_vmspace;
            vm_offset_t va = trunc_page(mtval);
            int rv;

            spl0();
            rv = vm_fault(&vm->vm_map, va, ftype, FALSE);
            if ((caddr_t)va >= vm->vm_maxsaddr) {
                if (rv == KERN_SUCCESS) {
                    unsigned nss = clrnd(btoc(USRSTACK - (unsigned)va));
                    if (nss > vm->vm_ssize)
                        vm->vm_ssize = nss;
                } else if (rv == KERN_PROTECTION_FAILURE) {
                    rv = KERN_INVALID_ADDRESS;
                }
            }
            if (rv == KERN_SUCCESS) {
                userret(p, tf, sticks);
                return;
            }
            trapsignal(p, (rv == KERN_PROTECTION_FAILURE) ? SIGBUS : SIGSEGV, mtval);
            userret(p, tf, sticks);
            return;
        }
    }

    if (from_user && p) {
        int sig = SIGILL;
        spl0();
        if (mcause == MCAUSE_BREAKPOINT)
            sig = SIGTRAP;
        else if (mcause == MCAUSE_LOAD_MISALIGN || mcause == MCAUSE_STORE_MISALIGN)
            sig = SIGBUS;
        trapsignal(p, sig, mtval);
        userret(p, tf, sticks);
        return;
    }

    panic("kernel trap mcause=%x pc=%x mtval=%x", mcause, pc, mtval);
}

int
cpu_singlestep(struct proc *p)
{
    return 0;
}
