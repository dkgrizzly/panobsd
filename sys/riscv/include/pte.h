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

#ifndef _RISCV_PTE_H_
#define _RISCV_PTE_H_

#ifndef LOCORE
typedef union pt_entry {
    unsigned int pt_entry;
} pt_entry_t;
#endif

#define PT_ENTRY_NULL   ((pt_entry_t *) 0)

/*
 * Direct SPEC-001 MTLB_ENTRYLO Layout:
 *  [31:12] PFN (phys_addr[31:12])
 *  [11:8]  Software-reserved bits (PG_WIRED, PG_RO, etc.)
 *  [7]     C (Cacheable)
 *  [6]     U (User accessible)
 *  [5]     X (Execute)
 *  [4]     W (Write permission)
 *  [3]     R (Read permission)
 *  [2]     G (Global, ignore ASID)
 *  [1]     D (Dirty, allows stores without MOD trap)
 *  [0]     V (Valid)
 */
#define PG_FRAME_MASK   0xfffff000u
#define PG_FRAME(x)     ((x) & PG_FRAME_MASK)
#define PG_PFNUM(pa)    ((pa) & PG_FRAME_MASK)

#define PG_RO           0x00000200u /* SW: read-only mapping */
#define PG_WIRED        0x00000100u /* SW: wired entry */
#define PG_C            0x00000080u /* HW: cacheable */
#define PG_U            0x00000040u /* HW: user accessible */
#define PG_X            0x00000020u /* HW: executable */
#define PG_W            0x00000010u /* HW: write permission */
#define PG_R            0x00000008u /* HW: read permission */
#define PG_G            0x00000004u /* HW: global */
#define PG_D            0x00000002u /* HW: dirty (store permitted) */
#define PG_V            0x00000001u /* HW: valid */

#define PG_UNCACHED     0x00000000u
#define PG_WBACK        PG_C
#define PG_WTHRU_WA     PG_C
#define PG_WTHRU_NWA    PG_C
#define PG_NV           0x00000000u

#if defined(KERNEL) && !defined(LOCORE)
#define kvtopte(va) \
    (Sysmap + (((unsigned)(va) - VM_MIN_KERNEL_ADDRESS) >> PGSHIFT))
#define ptetokv(pte) \
    ((((pt_entry_t *)(pte) - Sysmap) << PGSHIFT) + VM_MIN_KERNEL_ADDRESS)
#define kvtophys(va) \
    (PG_FRAME(kvtopte(va)->pt_entry) | ((unsigned)(va) & PGOFSET))

extern pt_entry_t *Sysmap;
extern u_int Sysmapsize;

extern void tlb_set_asid(unsigned asid);
extern void tlb_write_wired(unsigned index, unsigned hi, unsigned lo);
extern void tlb_flush_all(void);
extern void tlb_flush_asid(unsigned asid);
extern void tlb_flush_addr(unsigned hi);
extern void tlb_update(unsigned hi, unsigned lo);
#endif

#endif /* _RISCV_PTE_H_ */
