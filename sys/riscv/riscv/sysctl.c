/*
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
#include <sys/kernel.h>
#include <sys/proc.h>
#include <vm/vm.h>
#include <sys/sysctl.h>
#include <machine/cpu.h>
#include <machine/bootinfo.h>

extern dev_t cn_dev;

int
cpu_sysctl(int *name, u_int namelen, void *oldp, size_t *oldlenp,
    void *newp, size_t newlen, struct proc *p)
{
    if (namelen != 1)
        return ENOTDIR;

    switch (name[0]) {
    case CPU_CONSDEV:
        return sysctl_rdstruct(oldp, oldlenp, newp, &cn_dev, sizeof(cn_dev));
    case CPU_BOOTARGS:
        return sysctl_rdstring(oldp, oldlenp, newp,
            bootinfo_valid ? bootinfo.bootargs : "");
    default:
        break;
    }
    return EOPNOTSUPP;
}
