/*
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
#include <sys/buf.h>
#include <sys/stat.h>
#include <sys/fcntl.h>
#include <sys/ioctl.h>
#include <sys/disklabel.h>
#include <sys/systm.h>
#include <sys/conf.h>

#include <machine/machConst.h>
#include <machine/bootinfo.h>
#include "md.h"

#define mdunit(dev) ((minor(dev) & 8) >> 3)

static vm_offset_t md_base_kva;
static u_int32_t md_size_bytes;
static u_int32_t md_nsectors;
static struct diskpart md_part;

extern int physio __P((void (*)(struct buf *), struct buf *, dev_t,
    int, u_int (*)(struct buf *), struct uio *));
extern u_int minphys __P((struct buf *));

void
md_pano_attach(int unit)
{
    if (unit != 0)
        return;

    if (bootinfo_valid &&
        bootinfo.ramdisk_phys >= DRAM_PHYS_BASE &&
        bootinfo.ramdisk_size >= DEV_BSIZE) {
        md_base_kva = PHYS_TO_KSEG0(bootinfo.ramdisk_phys);
        md_size_bytes = bootinfo.ramdisk_size;
        md_nsectors = md_size_bytes >> DEV_BSHIFT;
        md_part.dp_type = PTYPE_BSDFFS;
        md_part.dp_offset = 0;
        md_part.dp_size = md_nsectors;
        printf("md0: %u kbytes ramdisk at 0x%08x\n",
            md_size_bytes >> 10, bootinfo.ramdisk_phys);
    } else {
        md_base_kva = 0;
        md_size_bytes = 0;
        md_nsectors = 0;
        printf("md0: not configured\n");
    }
}

int
mdopen(dev_t dev, int flags, int mode, struct proc *p)
{
    if (mdunit(dev) >= NMD || md_nsectors == 0)
        return ENXIO;
    return 0;
}

int
mdclose(dev_t dev, int flags, int mode, struct proc *p)
{
    return 0;
}

void
mdstrategy(struct buf *bp)
{
    u_int32_t offset_bytes;
    long nbytes;

    if (mdunit(bp->b_dev) >= NMD || md_nsectors == 0 || bp->b_blkno < 0) {
        bp->b_error = EINVAL;
        goto bad;
    }

    if ((u_int32_t)bp->b_blkno >= md_nsectors) {
        if ((u_int32_t)bp->b_blkno == md_nsectors) {
            bp->b_resid = bp->b_bcount;
            biodone(bp);
            return;
        }
        bp->b_error = EINVAL;
        goto bad;
    }

    offset_bytes = (u_int32_t)bp->b_blkno << DEV_BSHIFT;
    nbytes = bp->b_bcount;
    if (offset_bytes + (u_int32_t)nbytes > md_size_bytes)
        nbytes = (long)(md_size_bytes - offset_bytes);

    if (bp->b_flags & B_READ)
        bcopy((caddr_t)(md_base_kva + offset_bytes), bp->b_un.b_addr, nbytes);
    else
        bcopy(bp->b_un.b_addr, (caddr_t)(md_base_kva + offset_bytes), nbytes);

    bp->b_resid = bp->b_bcount - nbytes;
    biodone(bp);
    return;

bad:
    bp->b_flags |= B_ERROR;
    biodone(bp);
}

int
mdsize(dev_t dev)
{
    if (mdunit(dev) >= NMD)
        return -1;
    if ((minor(dev) & 7) != 0)
        return 0;
    return (int)md_nsectors;
}

int
mdioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    if (mdunit(dev) >= NMD || md_nsectors == 0)
        return ENXIO;

    switch (cmd) {
    case DIOCGETPART:
        *(struct diskpart *)data = md_part;
        return 0;
    default:
        return ENOTTY;
    }
}

int
mddump(dev_t dev)
{
    return ENXIO;
}

int
mdread(dev_t dev, struct uio *uio, int flags)
{
    return physio(mdstrategy, NULL, dev, B_READ, minphys, uio);
}

int
mdwrite(dev_t dev, struct uio *uio, int flags)
{
    return physio(mdstrategy, NULL, dev, B_WRITE, minphys, uio);
}
