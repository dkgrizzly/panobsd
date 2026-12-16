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

#ifndef _RISCV_VMPARAM_H_
#define _RISCV_VMPARAM_H_

#define USRTEXT         0x00400000u
#define USRSTACK        0x7fff0000u

#ifndef MAXTSIZ
#define MAXTSIZ         (16 * 1024 * 1024)
#endif
#ifndef DFLDSIZ
#define DFLDSIZ         (16 * 1024 * 1024)
#endif
#ifndef MAXDSIZ
#define MAXDSIZ         (32 * 1024 * 1024)
#endif
#ifndef DFLSSIZ
#define DFLSSIZ         (2 * 1024 * 1024)
#endif
#ifndef MAXSSIZ
#define MAXSSIZ         (8 * 1024 * 1024)
#endif

#define DMMIN           32
#define DMMAX           4096

#define SYSPTSIZE       4096
#define USRPTSIZE       1024
#ifndef USRIOSIZE
#define USRIOSIZE       32
#endif
#ifndef SHMMAXPGS
#define SHMMAXPGS       1024
#endif

#define LOOPPAGES       (maxfree - firstfree)
#define MAXSLP          20
#define SAFERSS         4

#define KLMAX           (1 / CLSIZE)
#define KLSEQL          (1 / CLSIZE)
#define KLIN            (1 / CLSIZE)
#define KLTXT           (1 / CLSIZE)
#define KLOUT           (1 / CLSIZE)

#define VM_MIN_ADDRESS          ((vm_offset_t)0x00000000u)
#define VM_MAXUSER_ADDRESS      ((vm_offset_t)0x7fff0000u)
#define VM_MAX_ADDRESS          ((vm_offset_t)0x7fff0000u)
#define VM_MIN_KERNEL_ADDRESS   ((vm_offset_t)0xc0000000u)
#define VM_MAX_KERNEL_ADDRESS   ((vm_offset_t)0xc4000000u)

#define VM_KMEM_SIZE            (NKMEMCLUSTERS * CLBYTES)
#define VM_MBUF_SIZE            (NMBCLUSTERS * MCLBYTES)
#define VM_PHYS_SIZE            (USRIOSIZE * CLBYTES)

#ifndef VM_PAGE_ALLOC_MEMORY
struct pmap_physseg {
    struct pv_head *pvent;
    char *attrs;
};
#endif

#endif /* _RISCV_VMPARAM_H_ */
