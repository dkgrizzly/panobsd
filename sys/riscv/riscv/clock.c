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
#include <sys/kernel.h>
#include <machine/machConst.h>
#include <machine/cpu.h>

#define SECDAY (24 * 60 * 60)
#define SECYR  (SECDAY * 365)

void
DELAY(int us)
{
    u_int32_t start;

    if (us <= 0)
        return;
    start = PANO_TIME_US_LO;
    while ((u_int32_t)(PANO_TIME_US_LO - start) < (u_int32_t)us)
        ;
}

void
udelay(int us)
{
    DELAY(us);
}

void
cpu_initclocks(void)
{
    u_int32_t hi1, lo, hi2;
    u_int64_t next;

    do {
        hi1 = PANO_TIME_US_HI;
        lo  = PANO_TIME_US_LO;
        hi2 = PANO_TIME_US_HI;
    } while (hi1 != hi2);

    next = (((u_int64_t)hi1 << 32) | lo) + (1000000u / hz);
    PANO_MTIMECMP_HI = 0xFFFFFFFFu;
    PANO_MTIMECMP_LO = (u_int32_t)next;
    PANO_MTIMECMP_HI = (u_int32_t)(next >> 32);
    stathz = profhz = hz;
}

void
setstatclockrate(int newhz)
{
}

void
inittodr(time_t base)
{
    if (base < 5 * SECYR)
        time.tv_sec = 6 * SECYR + 186 * SECDAY;
    else
        time.tv_sec = base;
    time.tv_usec = 0;
}

void
resettodr(void)
{
}
