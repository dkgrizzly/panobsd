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
#include <sys/conf.h>
#include <sys/buf.h>
#include <sys/systm.h>
#include <sys/malloc.h>

#include <machine/cpu.h>
#include <machine/machConst.h>
#include <machine/bootinfo.h>
#include <vm/vm.h>

int
mmrw(dev_t dev, struct uio *uio, int flags)
{
    u_long v;
    u_int c;
    struct iovec *iov;
    int error = 0;
    caddr_t zbuf = NULL;

    while (uio->uio_resid > 0 && error == 0) {
        iov = uio->uio_iov;
        if (iov->iov_len == 0) {
            uio->uio_iov++;
            uio->uio_iovcnt--;
            if (uio->uio_iovcnt < 0)
                panic("mmrw");
            continue;
        }
        switch (minor(dev)) {
        case 0: /* /dev/mem */
            v = (u_long)uio->uio_offset;
            c = iov->iov_len;
            if (v < DRAM_PHYS_BASE || v + c < v ||
                v + c > DRAM_PHYS_BASE + ctob(physmem))
                return EFAULT;
            v = PHYS_TO_KSEG0(v);
            error = uiomove((caddr_t)v, (int)c, uio);
            continue;

        case 1: /* /dev/kmem */
            v = (u_long)uio->uio_offset;
            c = iov->iov_len;
            if ((v >= KSEG0_BASE && v + c >= v &&
                 v + c <= KSEG0_BASE + ctob(physmem)) ||
                (v >= KSEG1_MEM_BASE && v + c >= v &&
                 v + c <= KSEG1_MEM_BASE + ctob(physmem)) ||
                (v >= PHYS_TO_KSEG1(PANOBSD_MSGBUF_ADDR) && v + c >= v &&
                 v + c <= PHYS_TO_KSEG1(PANOBSD_MSGBUF_ADDR) + NBPG) ||
                (v >= VM_MIN_KERNEL_ADDRESS && v + c >= v &&
                 kernacc((caddr_t)v, c, uio->uio_rw == UIO_READ ? B_READ : B_WRITE))) {
                error = uiomove((caddr_t)v, (int)c, uio);
                continue;
            }
            return EFAULT;

        case 2: /* /dev/null */
            if (uio->uio_rw == UIO_WRITE)
                uio->uio_resid = 0;
            return 0;

        case 12: /* /dev/zero */
            if (uio->uio_rw == UIO_WRITE) {
                c = iov->iov_len;
                break;
            }
            if (zbuf == NULL) {
                zbuf = (caddr_t)malloc(CLBYTES, M_TEMP, M_WAITOK);
                bzero(zbuf, CLBYTES);
            }
            c = min(iov->iov_len, CLBYTES);
            error = uiomove(zbuf, (int)c, uio);
            continue;

        default:
            return ENXIO;
        }
        if (error)
            break;
        iov->iov_base += c;
        iov->iov_len -= c;
        uio->uio_offset += c;
        uio->uio_resid -= c;
    }
    if (zbuf)
        free(zbuf, M_TEMP);
    return error;
}
