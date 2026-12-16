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

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/malloc.h>
#include <sys/buf.h>
#include <sys/vnode.h>
#include <sys/user.h>

#include <vm/vm.h>
#include <vm/vm_kern.h>
#include <vm/vm_page.h>

#include <machine/pte.h>
#include <machine/cpu.h>
#include <machine/assym.h>

int
cpu_fork(struct proc *p1, struct proc *p2)
{
    struct user *up = p2->p_addr;
    pt_entry_t *pte;
    int i;

    p2->p_md.md_regs = (int *)(UADDR + U_PCB_REGS);
    p2->p_md.md_flags = p1->p_md.md_flags;

    pte = kvtopte(up);
    for (i = 0; i < UPAGES; i++) {
        p2->p_md.md_upte[i] = pte->pt_entry & ~PG_G;
        pte++;
    }

    up->u_pcb = p1->p_addr->u_pcb;
    up->u_pcb.pcb_segtab = (void *)p2->p_vmspace->vm_pmap.pm_segtab;

#ifdef DIAGNOSTIC
    if (p1 != curproc)
        panic("cpu_fork: curproc");
#endif
    if (copykstack(up))
        return 1;
    return 0;
}

void
cpu_swapin(struct proc *p)
{
    struct user *up = p->p_addr;
    pt_entry_t *pte;
    int i;

    pte = kvtopte(up);
    for (i = 0; i < UPAGES; i++) {
        p->p_md.md_upte[i] = pte->pt_entry & ~PG_G;
        pte++;
    }
}

void
cpu_exit(struct proc *p)
{
    vmspace_free(p->p_vmspace);

    if (whichqs == 0)
        wakeup((caddr_t)&proc0);

    (void)splhigh();
    kmem_free(kernel_map, (vm_offset_t)p->p_addr, ctob(UPAGES));
    switch_exit(p);
    /* NOTREACHED */
}

int
cpu_coredump(struct proc *p, struct vnode *vp, struct ucred *cred)
{
    return vn_rdwr(UIO_WRITE, vp, (caddr_t)p->p_addr, ctob(UPAGES),
        (off_t)0, UIO_SYSSPACE, IO_NODELOCKED | IO_UNIT, cred, NULL, p);
}

void
pagemove(caddr_t from, caddr_t to, int size)
{
    pt_entry_t *fpte, *tpte;

    if (size % CLBYTES)
        panic("pagemove");
    fpte = kvtopte(from);
    tpte = kvtopte(to);
    while (size > 0) {
        *tpte = *fpte;
        fpte->pt_entry = PG_NV;
        tlb_flush_addr((unsigned)from & ~PGOFSET);
        tlb_update((unsigned)to & ~PGOFSET, tpte->pt_entry);
        fpte++;
        tpte++;
        size -= NBPG;
        from += NBPG;
        to += NBPG;
    }
}

extern vm_map_t phys_map;

void
vmapbuf(struct buf *bp, vm_size_t len)
{
    caddr_t addr;
    struct proc *p;
    int off;
    vm_offset_t kva;
    vm_offset_t pa;

    if (!(bp->b_flags & B_PHYS))
        panic("vmapbuf");
    addr = bp->b_saveaddr = bp->b_un.b_addr;
    off = (int)addr & PGOFSET;
    p = bp->b_proc;
    len = round_page(len + off);
    kva = kmem_alloc_wait(phys_map, len);
    bp->b_un.b_addr = (caddr_t)(kva + off);
    len = atop(len);
    while (len--) {
        pa = pmap_extract(vm_map_pmap(&p->p_vmspace->vm_map),
            (vm_offset_t)addr);
        if (pa == 0)
            panic("vmapbuf: null page frame");
        pmap_enter(vm_map_pmap(phys_map), kva, trunc_page(pa),
            VM_PROT_READ | VM_PROT_WRITE, TRUE);
        addr += PAGE_SIZE;
        kva += PAGE_SIZE;
    }
}

void
vunmapbuf(struct buf *bp, vm_size_t len)
{
    caddr_t addr = bp->b_un.b_addr;
    vm_offset_t kva;

    if (!(bp->b_flags & B_PHYS))
        panic("vunmapbuf");
    len = round_page(len + ((int)addr & PGOFSET));
    kva = (vm_offset_t)((int)addr & ~PGOFSET);
    kmem_free_wakeup(phys_map, kva, len);
    bp->b_un.b_addr = bp->b_saveaddr;
    bp->b_saveaddr = NULL;
}
