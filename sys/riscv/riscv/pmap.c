/*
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
#include <sys/malloc.h>
#include <sys/user.h>
#include <sys/buf.h>
#include <sys/msgbuf.h>
#ifdef SYSVSHM
#include <sys/shm.h>
#endif

#include <vm/vm_kern.h>
#include <vm/vm_page.h>
#include <vm/vm_pageout.h>

#include <machine/machConst.h>
#include <machine/bootinfo.h>
#include <machine/pte.h>
#include <machine/cpu.h>

extern void     pmap_remove_pv();

vm_page_t vm_page_alloc1 __P((void));
void vm_page_free1 __P((vm_page_t));

#ifndef PMAP_SEGTABSIZE
#define PMAP_SEGTABSIZE 512
#endif

typedef struct pv_entry {
    struct pv_entry *pv_next;
    struct pmap     *pv_pmap;
    vm_offset_t     pv_va;
} *pv_entry_t;

pv_entry_t      pv_table;
void            pmap_remove_pv __P((pmap_t, vm_offset_t, vm_offset_t));

#define pa_index(pa)    atop((pa) - first_phys_addr)
#define pa_to_pvh(pa)   (&pv_table[pa_index(pa)])

struct pmap     kernel_pmap_store;

vm_offset_t     avail_start;    /* PA of first available physical page */
vm_offset_t     avail_end;      /* PA of last available physical page */
vm_size_t       mem_size;       /* memory size in bytes */
vm_offset_t     virtual_avail;  /* VA of first avail page (KSEG2) */
vm_offset_t     virtual_end;    /* VA of last avail page (KSEG2) */

char            *pmap_attributes;
struct segtab   *free_segtab;
u_int           tlbpid_gen = 1;
int             tlbpid_cnt = 2;
pt_entry_t      *Sysmap;
u_int           Sysmapsize;

extern int      max_tlbpid;

static inline unsigned
pa_cache_bit(vm_offset_t pa)
{
    vm_size_t dsz = (bootinfo_valid && bootinfo.mem_size > 0)
        ? bootinfo.mem_size : (PANO_IS_G1() ? 0x02000000u : DRAM_PHYS_SIZE);
    if (pa >= DRAM_PHYS_BASE && pa < DRAM_PHYS_BASE + dsz)
        return PG_C;
    return 0;
}

static inline unsigned
attr_index(vm_offset_t pa)
{
    return atop(pa - DRAM_PHYS_BASE);
}

void
pmap_bootstrap(vm_offset_t firstaddr, vm_offset_t phys_end_pa)
{
    int pv_tabsz;
    vm_offset_t start = firstaddr;

#define valloc(name, type, num) \
    firstaddr = (firstaddr + 7) & ~7u; \
    (name) = (type *)firstaddr; firstaddr = (vm_offset_t)((name) + (num))

    Sysmapsize = (VM_KMEM_SIZE + VM_MBUF_SIZE + VM_PHYS_SIZE +
        nbuf * MAXBSIZE) / NBPG + 256 + 128;
#ifdef SYSVSHM
    Sysmapsize += shminfo.shmall;
#endif
    valloc(Sysmap, pt_entry_t, Sysmapsize);

    valloc(pmap_attributes, char, physmem);

    pv_tabsz = physmem;
    valloc(pv_table, struct pv_entry, pv_tabsz);

    firstaddr = riscv_round_page(firstaddr);
    bzero((caddr_t)start, firstaddr - start);

    avail_start = KSEG0_TO_PHYS(firstaddr);
    avail_end = riscv_trunc_page(phys_end_pa);
    mem_size = avail_end - avail_start;

    virtual_avail = VM_MIN_KERNEL_ADDRESS;
    virtual_end = VM_MIN_KERNEL_ADDRESS + Sysmapsize * NBPG;

    simple_lock_init(&kernel_pmap_store.pm_lock);
    kernel_pmap_store.pm_count = 1;
}

void *
pmap_bootstrap_alloc(int size)
{
    vm_offset_t val;
    extern boolean_t vm_page_startup_initialized;

    if (vm_page_startup_initialized)
        panic("pmap_bootstrap_alloc: called after startup initialized");

    val = PHYS_TO_KSEG0(avail_start);
    avail_start += (size + 7) & ~7;
    bzero((caddr_t)val, size);
    return (void *)val;
}

void
pmap_init(vm_offset_t phys_start, vm_offset_t phys_end)
{
}

pmap_t
pmap_create(vm_size_t size)
{
    pmap_t pmap;

    if (size)
        return NULL;
    pmap = (pmap_t)malloc(sizeof *pmap, M_VMPMAP, M_WAITOK);
    bzero(pmap, sizeof(*pmap));
    pmap_pinit(pmap);
    return pmap;
}

void
pmap_pinit(pmap_t pmap)
{
    int i, s;
    extern struct vmspace vmspace0;
    extern struct user *proc0paddr;

    simple_lock_init(&pmap->pm_lock);
    pmap->pm_count = 1;
    if (free_segtab) {
        s = splimp();
        pmap->pm_segtab = free_segtab;
        free_segtab = *(struct segtab **)free_segtab;
        pmap->pm_segtab->seg_tab[0] = NULL;
        splx(s);
    } else {
        struct segtab *stp;
        vm_page_t mem;

        mem = vm_page_alloc1();
        if (!mem)
            panic("pmap_pinit: out of pages");
        pmap_zero_page(VM_PAGE_TO_PHYS(mem));
        pmap->pm_segtab = stp =
            (struct segtab *)PHYS_TO_KSEG0(VM_PAGE_TO_PHYS(mem));
        i = NBPG / sizeof(struct segtab);
        s = splimp();
        while (--i != 0) {
            stp++;
            *(struct segtab **)stp = free_segtab;
            free_segtab = stp;
        }
        splx(s);
    }
#ifdef DIAGNOSTIC
    for (i = 0; i < PMAP_SEGTABSIZE; i++) {
        if (pmap->pm_segtab->seg_tab[i] != 0)
            panic("pmap_pinit: pm_segtab != 0");
    }
#endif
    if (pmap == &vmspace0.vm_pmap) {
        extern void *cur_segtab;
        pmap->pm_tlbpid = 1;
        pmap->pm_tlbgen = tlbpid_gen;
        proc0paddr->u_pcb.pcb_segtab = (void *)pmap->pm_segtab;
        cur_segtab = (void *)pmap->pm_segtab;
    } else {
        pmap->pm_tlbpid = 0;
        pmap->pm_tlbgen = 0;
    }
}

void
pmap_destroy(pmap_t pmap)
{
    int count;

    if (pmap == NULL)
        return;

    simple_lock(&pmap->pm_lock);
    count = --pmap->pm_count;
    simple_unlock(&pmap->pm_lock);
    if (count == 0) {
        pmap_release(pmap);
        free((caddr_t)pmap, M_VMPMAP);
    }
}

void
pmap_release(pmap_t pmap)
{
    if (pmap->pm_segtab) {
        pt_entry_t *pte;
        int i, s;

        for (i = 0; i < PMAP_SEGTABSIZE; i++) {
            pte = pmap->pm_segtab->seg_tab[i];
            if (!pte)
                continue;
            vm_page_free1(PHYS_TO_VM_PAGE(KSEG0_TO_PHYS(pte)));
#ifdef DIAGNOSTIC
            {
                int j;
                for (j = 0; j < NPTEPG; j++) {
                    if (pte[j].pt_entry)
                        panic("pmap_release: segmap not empty");
                }
            }
#endif
            pmap->pm_segtab->seg_tab[i] = NULL;
        }
        s = splimp();
        *(struct segtab **)pmap->pm_segtab = free_segtab;
        free_segtab = pmap->pm_segtab;
        splx(s);
        pmap->pm_segtab = NULL;
    }
}

void
pmap_reference(pmap_t pmap)
{
    if (pmap != NULL) {
        simple_lock(&pmap->pm_lock);
        pmap->pm_count++;
        simple_unlock(&pmap->pm_lock);
    }
}

void
pmap_remove(pmap_t pmap, vm_offset_t sva, vm_offset_t eva)
{
    vm_offset_t nssva;
    pt_entry_t *pte;
    unsigned entry;

    if (pmap == NULL)
        return;

    if (!pmap->pm_segtab) {
#ifdef DIAGNOSTIC
        if (sva < VM_MIN_KERNEL_ADDRESS || eva > virtual_end)
            panic("pmap_remove: kva not in range");
#endif
        pte = kvtopte(sva);
        for (; sva < eva; sva += NBPG, pte++) {
            entry = pte->pt_entry;
            if (!(entry & PG_V))
                continue;
            if (entry & PG_WIRED)
                pmap->pm_stats.wired_count--;
            pmap->pm_stats.resident_count--;
            pmap_remove_pv(pmap, sva, PG_FRAME(entry));
            pte->pt_entry = PG_NV;
            tlb_flush_addr(sva & ~PGOFSET);
        }
        return;
    }

#ifdef DIAGNOSTIC
    if (eva > VM_MAXUSER_ADDRESS)
        panic("pmap_remove: uva not in range");
#endif
    while (sva < eva) {
        nssva = riscv_trunc_seg(sva) + NBSEG;
        if (nssva == 0 || nssva > eva)
            nssva = eva;
        if (!(pte = pmap_segmap(pmap, sva))) {
            sva = nssva;
            continue;
        }
        pte += (sva >> PGSHIFT) & (NPTEPG - 1);
        for (; sva < nssva; sva += NBPG, pte++) {
            entry = pte->pt_entry;
            if (!(entry & PG_V))
                continue;
            if (entry & PG_WIRED)
                pmap->pm_stats.wired_count--;
            pmap->pm_stats.resident_count--;
            pmap_remove_pv(pmap, sva, PG_FRAME(entry));
            pte->pt_entry = PG_NV;
            if (pmap->pm_tlbgen == tlbpid_gen)
                tlb_flush_addr((sva & ~PGOFSET) | pmap->pm_tlbpid);
        }
    }
}

void
pmap_page_protect(vm_offset_t pa, vm_prot_t prot)
{
    pv_entry_t pv;
    vm_offset_t va;
    int s;

    if (!IS_VM_PHYSADDR(pa))
        return;

    switch (prot) {
    case VM_PROT_READ | VM_PROT_WRITE:
    case VM_PROT_ALL:
        break;

    case VM_PROT_READ:
    case VM_PROT_READ | VM_PROT_EXECUTE:
        pv = pa_to_pvh(pa);
        s = splimp();
        if (pv->pv_pmap != NULL) {
            for (; pv; pv = pv->pv_next) {
                va = pv->pv_va;
                pmap_protect(pv->pv_pmap, va, va + PAGE_SIZE, prot);
            }
        }
        splx(s);
        break;

    default:
        pv = pa_to_pvh(pa);
        s = splimp();
        while (pv->pv_pmap != NULL)
            pmap_remove(pv->pv_pmap, pv->pv_va, pv->pv_va + PAGE_SIZE);
        splx(s);
        break;
    }
}

void
pmap_protect(pmap_t pmap, vm_offset_t sva, vm_offset_t eva, vm_prot_t prot)
{
    vm_offset_t nssva;
    pt_entry_t *pte;
    unsigned entry;
    u_int pmask;

    if (pmap == NULL)
        return;

    if ((prot & (VM_PROT_READ | VM_PROT_WRITE | VM_PROT_EXECUTE)) == VM_PROT_NONE) {
        pmap_remove(pmap, sva, eva);
        return;
    }

    pmask = (prot & VM_PROT_WRITE) ? (PG_W | PG_D) : 0;
    if (prot & VM_PROT_EXECUTE)
        pmask |= PG_X;

    if (!pmap->pm_segtab) {
#ifdef DIAGNOSTIC
        if (sva < VM_MIN_KERNEL_ADDRESS || eva > virtual_end)
            panic("pmap_protect: kva not in range");
#endif
        pte = kvtopte(sva);
        for (; sva < eva; sva += NBPG, pte++) {
            entry = pte->pt_entry;
            if (!(entry & PG_V))
                continue;
            entry = (entry & ~(PG_W | PG_D | PG_X)) | pmask;
            pte->pt_entry = entry;
            tlb_update(sva & ~PGOFSET, entry);
        }
        return;
    }

#ifdef DIAGNOSTIC
    if (eva > VM_MAXUSER_ADDRESS)
        panic("pmap_protect: uva not in range");
#endif
    while (sva < eva) {
        nssva = riscv_trunc_seg(sva) + NBSEG;
        if (nssva == 0 || nssva > eva)
            nssva = eva;
        if (!(pte = pmap_segmap(pmap, sva))) {
            sva = nssva;
            continue;
        }
        pte += (sva >> PGSHIFT) & (NPTEPG - 1);
        for (; sva < nssva; sva += NBPG, pte++) {
            entry = pte->pt_entry;
            if (!(entry & PG_V))
                continue;
            entry = (entry & ~(PG_W | PG_D | PG_X)) | pmask;
            pte->pt_entry = entry;
            if (pmap->pm_tlbgen == tlbpid_gen)
                tlb_update((sva & ~PGOFSET) | pmap->pm_tlbpid, entry);
        }
    }
}

void
pmap_enter(pmap_t pmap, vm_offset_t va, vm_offset_t pa, vm_prot_t prot,
    boolean_t wired)
{
    pt_entry_t *pte;
    u_int npte;
    vm_page_t mem;

#ifdef DIAGNOSTIC
    if (!pmap)
        panic("pmap_enter: pmap");
    if (!pmap->pm_segtab) {
        if (va < VM_MIN_KERNEL_ADDRESS || va >= virtual_end)
            panic("pmap_enter: kva");
    } else {
        if (va >= VM_MAXUSER_ADDRESS)
            panic("pmap_enter: uva");
    }
#endif

    npte = pa_cache_bit(pa) | PG_R | PG_V;
    if (prot & VM_PROT_EXECUTE) {
        npte |= PG_X;
        tlb_flush_icache();
    }

    if (IS_VM_PHYSADDR(pa)) {
        pv_entry_t pv, npv;
        int s;

        if (prot & VM_PROT_WRITE) {
            mem = PHYS_TO_VM_PAGE(pa);
            npte |= PG_W;
            if (!pmap->pm_segtab) {
                npte |= PG_D;
                mem->flags &= ~PG_CLEAN;
            } else if ((pmap_attributes[attr_index(pa)] & PMAP_ATTR_MOD) ||
                !(mem->flags & PG_CLEAN)) {
                npte |= PG_D;
                mem->flags &= ~PG_CLEAN;
            }
        }

        pv = pa_to_pvh(pa);
        s = splimp();
        if (pv->pv_pmap == NULL) {
            pv->pv_va = va;
            pv->pv_pmap = pmap;
            pv->pv_next = NULL;
        } else {
            for (npv = pv; npv; npv = npv->pv_next) {
                if (pmap == npv->pv_pmap && va == npv->pv_va)
                    goto fnd;
            }
            npv = (pv_entry_t)malloc(sizeof *npv, M_VMPVENT, M_NOWAIT);
            if (!npv)
                panic("pmap_enter: malloc failed");
            npv->pv_va = va;
            npv->pv_pmap = pmap;
            npv->pv_next = pv->pv_next;
            pv->pv_next = npv;
        fnd:
            ;
        }
        splx(s);
    } else {
        if (prot & VM_PROT_WRITE)
            npte |= PG_W | PG_D;
    }

    if (wired)
        npte |= PG_WIRED;

    if (!pmap->pm_segtab) {
        pte = kvtopte(va);
        npte |= PG_PFNUM(pa) | PG_G;
        if (!(pte->pt_entry & PG_V)) {
            pmap->pm_stats.resident_count++;
            if (wired)
                pmap->pm_stats.wired_count++;
        } else {
            if (wired && !(pte->pt_entry & PG_WIRED))
                pmap->pm_stats.wired_count++;
            else if (!wired && (pte->pt_entry & PG_WIRED))
                pmap->pm_stats.wired_count--;
        }
        pte->pt_entry = npte;
        tlb_update(va & ~PGOFSET, npte);
        return;
    }

    pte = pmap_segmap(pmap, va);
    if (!pte) {
        mem = vm_page_alloc1();
        if (!mem)
            panic("pmap_enter: out of segmap pages");
        pmap_zero_page(VM_PAGE_TO_PHYS(mem));
        pte = (pt_entry_t *)PHYS_TO_KSEG0(VM_PAGE_TO_PHYS(mem));
        pmap_segmap(pmap, va) = pte;
    }
    pte += (va >> PGSHIFT) & (NPTEPG - 1);
    if (!(pte->pt_entry & PG_V)) {
        pmap->pm_stats.resident_count++;
        if (wired)
            pmap->pm_stats.wired_count++;
    } else {
        if (wired && !(pte->pt_entry & PG_WIRED))
            pmap->pm_stats.wired_count++;
        else if (!wired && (pte->pt_entry & PG_WIRED))
            pmap->pm_stats.wired_count--;
    }

    npte |= PG_PFNUM(pa) | PG_U;
    pte->pt_entry = npte;
    if (pmap->pm_tlbgen == tlbpid_gen)
        tlb_update((va & ~PGOFSET) | pmap->pm_tlbpid, npte);
}

void
pmap_change_wiring(pmap_t pmap, vm_offset_t va, boolean_t wired)
{
    pt_entry_t *pte;
    u_int p;

    if (pmap == NULL)
        return;

    p = wired ? PG_WIRED : 0;

    if (!pmap->pm_segtab) {
        pte = kvtopte(va);
        if (!(pte->pt_entry & PG_WIRED) && p)
            pmap->pm_stats.wired_count++;
        else if ((pte->pt_entry & PG_WIRED) && !p)
            pmap->pm_stats.wired_count--;
        if (pte->pt_entry & PG_V) {
            pte->pt_entry = (pte->pt_entry & ~PG_WIRED) | p;
            tlb_update(va & ~PGOFSET, pte->pt_entry);
        }
        return;
    }

    pte = pmap_segmap(pmap, va);
    if (!pte)
        return;
    pte += (va >> PGSHIFT) & (NPTEPG - 1);
    if (!(pte->pt_entry & PG_WIRED) && p)
        pmap->pm_stats.wired_count++;
    else if ((pte->pt_entry & PG_WIRED) && !p)
        pmap->pm_stats.wired_count--;
    if (pte->pt_entry & PG_V) {
        pte->pt_entry = (pte->pt_entry & ~PG_WIRED) | p;
        if (pmap->pm_tlbgen == tlbpid_gen)
            tlb_update((va & ~PGOFSET) | pmap->pm_tlbpid, pte->pt_entry);
    }
}

vm_offset_t
pmap_extract(pmap_t pmap, vm_offset_t va)
{
    vm_offset_t pa;
    pt_entry_t *pte;

    if (!pmap->pm_segtab) {
        if (va >= KSEG0_BASE && va < KSEG0_END)
            return KSEG0_TO_PHYS(va);
        if (va >= KSEG1_MEM_BASE && va < KSEG1_MEM_END)
            return KSEG1_TO_PHYS(va);
        if (va < VM_MIN_KERNEL_ADDRESS || va >= virtual_end)
            return 0;
        pte = kvtopte(va);
        if (!(pte->pt_entry & PG_V))
            return 0;
        pa = PG_FRAME(pte->pt_entry) | (va & PGOFSET);
    } else {
        if (!(pte = pmap_segmap(pmap, va)))
            return 0;
        pte += (va >> PGSHIFT) & (NPTEPG - 1);
        if (!(pte->pt_entry & PG_V))
            return 0;
        pa = PG_FRAME(pte->pt_entry) | (va & PGOFSET);
    }
    return pa;
}

void
pmap_copy(pmap_t dst_pmap, pmap_t src_pmap, vm_offset_t dst_addr,
    vm_size_t len, vm_offset_t src_addr)
{
}

void
pmap_update(void)
{
}

void
pmap_collect(pmap_t pmap)
{
}

void
pmap_activate(pmap_t pmap, struct pcb *pcbp)
{
    pmap_alloc_tlbpid(pmap);
    if (pcbp == &curproc->p_addr->u_pcb) {
        extern void *cur_segtab;
        cur_segtab = (void *)pmap->pm_segtab;
        tlb_set_asid(pmap->pm_tlbpid);
    }
}

void
pmap_zero_page(vm_offset_t phys)
{
    bzero((caddr_t)PHYS_TO_KSEG0(phys), NBPG);
}

void
pmap_copy_page(vm_offset_t src, vm_offset_t dst)
{
    bcopy((caddr_t)PHYS_TO_KSEG0(src), (caddr_t)PHYS_TO_KSEG0(dst), NBPG);
}

void
pmap_pageable(pmap_t pmap, vm_offset_t sva, vm_offset_t eva, boolean_t pageable)
{
}

void
pmap_clear_modify(vm_offset_t pa)
{
    if (IS_VM_PHYSADDR(pa)) {
        pmap_attributes[attr_index(pa)] &= ~PMAP_ATTR_MOD;
        PHYS_TO_VM_PAGE(pa)->flags |= PG_CLEAN;
    }
}

void
pmap_set_modified(vm_offset_t pa)
{
    if (IS_VM_PHYSADDR(pa)) {
        pmap_attributes[attr_index(pa)] |= PMAP_ATTR_MOD;
        PHYS_TO_VM_PAGE(pa)->flags &= ~PG_CLEAN;
    }
}

void
pmap_clear_reference(vm_offset_t pa)
{
    if (IS_VM_PHYSADDR(pa))
        pmap_attributes[attr_index(pa)] &= ~PMAP_ATTR_REF;
}

boolean_t
pmap_is_referenced(vm_offset_t pa)
{
    if (IS_VM_PHYSADDR(pa))
        return (pmap_attributes[attr_index(pa)] & PMAP_ATTR_REF) != 0;
    return FALSE;
}

boolean_t
pmap_is_modified(vm_offset_t pa)
{
    if (IS_VM_PHYSADDR(pa))
        return ((pmap_attributes[attr_index(pa)] & PMAP_ATTR_MOD) != 0 ||
            !(PHYS_TO_VM_PAGE(pa)->flags & PG_CLEAN));
    return FALSE;
}

vm_offset_t
pmap_phys_address(int ppn)
{
    return riscv_ptob(ppn);
}

int
pmap_alloc_tlbpid(pmap_t pmap)
{
    if (pmap->pm_tlbgen != tlbpid_gen) {
        int id = tlbpid_cnt;
        if (id >= max_tlbpid) {
            tlb_flush_all();
            tlbpid_gen++;
            id = 2;
        }
        tlbpid_cnt = id + 1;
        pmap->pm_tlbpid = id;
        pmap->pm_tlbgen = tlbpid_gen;
    }
    return pmap->pm_tlbpid;
}

void
pmap_remove_pv(pmap_t pmap, vm_offset_t va, vm_offset_t pa)
{
    pv_entry_t pv, npv;
    int s;

    if (!IS_VM_PHYSADDR(pa))
        return;
    pv = pa_to_pvh(pa);
    s = splimp();
    if (pmap == pv->pv_pmap && va == pv->pv_va) {
        npv = pv->pv_next;
        if (npv) {
            *pv = *npv;
            free((caddr_t)npv, M_VMPVENT);
        } else {
            pv->pv_pmap = NULL;
        }
    } else {
        for (npv = pv->pv_next; npv; pv = npv, npv = npv->pv_next) {
            if (pmap == npv->pv_pmap && va == npv->pv_va) {
                pv->pv_next = npv->pv_next;
                free((caddr_t)npv, M_VMPVENT);
                splx(s);
                return;
            }
        }
#ifdef DIAGNOSTIC
        panic("pmap_remove_pv: not found");
#endif
    }
    splx(s);
}

vm_page_t
vm_page_alloc1(void)
{
    vm_page_t mem;
    int spl;

    spl = splimp();
    simple_lock(&vm_page_queue_free_lock);
    if (vm_page_queue_free.tqh_first == NULL) {
        simple_unlock(&vm_page_queue_free_lock);
        splx(spl);
        return NULL;
    }

    mem = vm_page_queue_free.tqh_first;
    TAILQ_REMOVE(&vm_page_queue_free, mem, pageq);
    cnt.v_free_count--;
    simple_unlock(&vm_page_queue_free_lock);
    splx(spl);

    mem->flags = PG_BUSY | PG_CLEAN | PG_FAKE;
    mem->wire_count = 0;

    if (cnt.v_free_count < cnt.v_free_min ||
        (cnt.v_free_count < cnt.v_free_target &&
         cnt.v_inactive_count < cnt.v_inactive_target))
        thread_wakeup(&vm_pages_needed);
    return mem;
}

void
vm_page_free1(vm_page_t mem)
{
    if (mem->flags & PG_ACTIVE) {
        TAILQ_REMOVE(&vm_page_queue_active, mem, pageq);
        mem->flags &= ~PG_ACTIVE;
        cnt.v_active_count--;
    }

    if (mem->flags & PG_INACTIVE) {
        TAILQ_REMOVE(&vm_page_queue_inactive, mem, pageq);
        mem->flags &= ~PG_INACTIVE;
        cnt.v_inactive_count--;
    }

    if (!(mem->flags & PG_FICTITIOUS)) {
        int spl = splimp();
        simple_lock(&vm_page_queue_free_lock);
        TAILQ_INSERT_TAIL(&vm_page_queue_free, mem, pageq);
        cnt.v_free_count++;
        simple_unlock(&vm_page_queue_free_lock);
        splx(spl);
    }
}
