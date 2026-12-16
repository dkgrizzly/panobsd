/*
 * Copyright (c) 1987 Carnegie-Mellon University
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

#ifndef _RISCV_PMAP_H_
#define _RISCV_PMAP_H_

#define riscv_trunc_seg(x)  ((unsigned)(x) & ~SEGOFSET)
#define pmap_segmap(m, v)   ((m)->pm_segtab->seg_tab[((v) >> SEGSHIFT)])
#define PMAP_SEGTABSIZE     512

union pt_entry;

struct segtab {
    union pt_entry *seg_tab[PMAP_SEGTABSIZE];
};

typedef struct pmap {
    int                    pm_count;
    simple_lock_data_t     pm_lock;
    struct pmap_statistics pm_stats;
    int                    pm_tlbpid;
    u_int                  pm_tlbgen;
    struct segtab         *pm_segtab;
} *pmap_t;

#define PMAP_ATTR_MOD       0x01
#define PMAP_ATTR_REF       0x02

#ifdef KERNEL
extern char *pmap_attributes;
extern struct pmap kernel_pmap_store;
#define kernel_pmap (&kernel_pmap_store)

#define pmap_resident_count(pmap)   ((pmap)->pm_stats.resident_count)
#define pmap_wired_count(pmap)      ((pmap)->pm_stats.wired_count)
#endif

#endif /* _RISCV_PMAP_H_ */
