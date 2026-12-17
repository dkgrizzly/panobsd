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
#include <sys/conf.h>
#include <sys/dkstat.h>

int cold = 1;
int dkn = 0;
int cpuspeed = 50;

extern void uart_pano_attach __P((int));
extern void md_pano_attach __P((int));
extern void fb_pano_attach __P((int));
extern void audio_pano_attach __P((int));
extern void ulpi_pano_attach __P((int));
extern void sd_pano_attach __P((int));
extern void loopattach __P((int));
extern void if_pano_attach __P((int));
extern void setconf __P((void));

void
swapconf(void)
{
    struct swdevt *swp;
    int nblks;

    for (swp = swdevt; swp->sw_dev != NODEV; swp++) {
        if (bdevsw[major(swp->sw_dev)].d_psize) {
            nblks = (*bdevsw[major(swp->sw_dev)].d_psize)(swp->sw_dev);
            if (nblks != -1 &&
                (swp->sw_nblks == 0 || swp->sw_nblks > nblks))
                swp->sw_nblks = nblks;
        }
    }
    dumpconf();
}

void
configure(void)
{
    dk_ndrive = 0;
    uart_pano_attach(0);
    md_pano_attach(0);
    fb_pano_attach(0);
    audio_pano_attach(0);
    crypto_pano_attach(0);
    ulpi_pano_attach(0);
    sd_pano_attach(0);
    loopattach(1);
    if_pano_attach(0);
    setconf();
    swapconf();
    cold = 0;
}
