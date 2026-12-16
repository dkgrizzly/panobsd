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

#ifndef _RISCV_PARAM_H_
#define _RISCV_PARAM_H_

#define MACHINE         "riscv"
#define NCPUS           1

#define ALIGNBYTES      7
#define ALIGN(p)        (((u_int)(p) + ALIGNBYTES) & ~ALIGNBYTES)

#define NBPG            4096
#define PGOFSET         (NBPG - 1)
#define PGSHIFT         12
#define NPTEPG          (NBPG / 4)

#define NBSEG           0x400000
#define SEGOFSET        (NBSEG - 1)
#define SEGSHIFT        22

#define KERNBASE        0x80000000u

#define DEV_BSIZE       512
#define DEV_BSHIFT      9
#define BLKDEV_IOSIZE   4096
#define MAXPHYS         (8 * 1024)

#define CLSIZE          1
#define CLSIZELOG2      0

#define SSIZE           1
#define SINCR           1

#define UPAGES          2
#define UADDR           0xffffc000u
#define UVPN            (UADDR >> PGSHIFT)
#define KERNELSTACK     (UADDR + UPAGES * NBPG)

#define MSIZE           128
#define MCLBYTES        512
#define MCLSHIFT        9
#define MCLOFSET        (MCLBYTES - 1)
#ifndef NMBCLUSTERS
#define NMBCLUSTERS     64
#endif
#ifndef NKMEMCLUSTERS
#define NKMEMCLUSTERS   (256 * 1024 / CLBYTES)
#endif

#define ctod(x)         ((x) << (PGSHIFT - DEV_BSHIFT))
#define dtoc(x)         ((x) >> (PGSHIFT - DEV_BSHIFT))
#define ctob(x)         ((x) << PGSHIFT)
#define btoc(x)         (((unsigned)(x) + (NBPG - 1)) >> PGSHIFT)
#define btodb(bytes)    ((bytes) >> DEV_BSHIFT)
#define dbtob(db)       ((db) << DEV_BSHIFT)
#define bdbtofsb(bn)    ((bn) / (BLKDEV_IOSIZE / DEV_BSIZE))

#define riscv_round_page(x)  ((((unsigned)(x)) + NBPG - 1) & ~(NBPG - 1))
#define riscv_trunc_page(x)  ((unsigned)(x) & ~(NBPG - 1))
#define riscv_btop(x)        ((unsigned)(x) >> PGSHIFT)
#define riscv_ptob(x)        ((unsigned)(x) << PGSHIFT)

#ifndef LOCORE
#ifdef KERNEL
#include <machine/cpu.h>
void DELAY(int us);
#endif

#ifndef _SIMPLELOCK_H_
#define _SIMPLELOCK_H_
struct simplelock {
    int lock_data;
};
#endif /* _SIMPLELOCK_H_ */
#endif /* !LOCORE */

#endif /* _RISCV_PARAM_H_ */
