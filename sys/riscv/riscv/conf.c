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
#include <sys/buf.h>
#include <sys/ioctl.h>
#include <sys/proc.h>
#include <sys/vnode.h>
#include <sys/tty.h>
#include <sys/conf.h>

int     rawread     __P((dev_t, struct uio *, int));
int     rawwrite    __P((dev_t, struct uio *, int));
void    swstrategy  __P((struct buf *));
int     ttselect    __P((dev_t, int, struct proc *));

#define dev_type_open(n)        int n __P((dev_t, int, int, struct proc *))
#define dev_type_close(n)       int n __P((dev_t, int, int, struct proc *))
#define dev_type_strategy(n)    void n __P((struct buf *))
#define dev_type_ioctl(n) \
    int n __P((dev_t, u_long, caddr_t, int, struct proc *))

#define dev_type_dump(n)        int n __P(())
#define dev_type_size(n)        int n __P((dev_t))

#define dev_decl(n,t)   __CONCAT(dev_type_,t)(__CONCAT(n,t))
#define dev_init(c,n,t) \
    (c > 0 ? __CONCAT(n,t) : (__CONCAT(dev_type_,t)((*))) enxio)
#define dev_size_init(c,n)      (c > 0 ? __CONCAT(n,size) : 0)

#define bdev_decl(n) \
    dev_decl(n,open); dev_decl(n,close); dev_decl(n,strategy); \
    dev_decl(n,ioctl); dev_decl(n,dump); dev_decl(n,size)

#define bdev_disk_init(c,n) { \
    dev_init(c,n,open), (dev_type_close((*))) nullop, \
    dev_init(c,n,strategy), dev_init(c,n,ioctl), \
    dev_init(c,n,dump), dev_size_init(c,n), D_DISK }

#define bdev_swap_init() { \
    (dev_type_open((*))) enodev, (dev_type_close((*))) enodev, \
    swstrategy, (dev_type_ioctl((*))) enodev, \
    (dev_type_dump((*))) enodev, (dev_type_size((*))) enodev, 0 }

#include "md.h"
bdev_decl(md);
#include "sd.h"
bdev_decl(sd);

struct bdevsw bdevsw[] = {
    bdev_disk_init(NMD, md),    /* 0: memory ramdisk */
    bdev_swap_init(),           /* 1: swap pseudo-device */
    bdev_disk_init(NSD, sd),    /* 2: USB mass storage disk */
};

int nblkdev = sizeof(bdevsw) / sizeof(bdevsw[0]);

#define dev_type_read(n)        int n __P((dev_t, struct uio *, int))
#define dev_type_write(n)       int n __P((dev_t, struct uio *, int))
#define dev_type_stop(n)        int n __P((struct tty *, int))
#define dev_type_reset(n)       int n __P((int))
#define dev_type_select(n)      int n __P((dev_t, int, struct proc *))
#define dev_type_map(n)         int n __P(())

#define cdev_decl(n) \
    dev_decl(n,open); dev_decl(n,close); dev_decl(n,read); \
    dev_decl(n,write); dev_decl(n,ioctl); dev_decl(n,stop); \
    dev_decl(n,reset); dev_decl(n,select); dev_decl(n,map); \
    dev_decl(n,strategy); extern struct tty __CONCAT(n,_tty)[]

#define dev_tty_init(c,n)       (c > 0 ? __CONCAT(n,_tty) : 0)

#define cdev_disk_init(c,n) { \
    dev_init(c,n,open), (dev_type_close((*))) nullop, dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) enodev, \
    (dev_type_reset((*))) nullop, 0, seltrue, (dev_type_map((*))) enodev, \
    dev_init(c,n,strategy), D_DISK }

#define cdev_tty_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), dev_init(c,n,stop), \
    (dev_type_reset((*))) nullop, dev_tty_init(c,n), ttselect, \
    (dev_type_map((*))) enodev, 0, D_TTY }

#define cdev_cn_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, dev_init(c,n,select), \
    (dev_type_map((*))) enodev, 0, D_TTY }

#define cdev_notdef() { \
    (dev_type_open((*))) enodev, (dev_type_close((*))) enodev, \
    (dev_type_read((*))) enodev, (dev_type_write((*))) enodev, \
    (dev_type_ioctl((*))) enodev, (dev_type_stop((*))) enodev, \
    (dev_type_reset((*))) nullop, 0, seltrue, \
    (dev_type_map((*))) enodev, 0 }

cdev_decl(cn);
cdev_decl(ctty);
#define cdev_ctty_init(c,n) { \
    dev_init(c,n,open), (dev_type_close((*))) nullop, dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, dev_init(c,n,select), \
    (dev_type_map((*))) enodev, 0, D_TTY }

dev_type_read(mmrw);
#define cdev_mm_init(c,n) { \
    (dev_type_open((*))) nullop, (dev_type_close((*))) nullop, mmrw, \
    mmrw, (dev_type_ioctl((*))) enodev, (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, seltrue, (dev_type_map((*))) enodev, 0 }

#define cdev_swap_init(c,n) { \
    (dev_type_open((*))) nullop, (dev_type_close((*))) nullop, rawread, \
    rawwrite, (dev_type_ioctl((*))) enodev, (dev_type_stop((*))) enodev, \
    (dev_type_reset((*))) nullop, 0, (dev_type_select((*))) enodev, \
    (dev_type_map((*))) enodev, dev_init(c,n,strategy) }

#include "pty.h"
#define pts_tty     pt_tty
#define ptsioctl    ptyioctl
cdev_decl(pts);
#define ptc_tty     pt_tty
#define ptcioctl    ptyioctl
cdev_decl(ptc);
#define cdev_ptc_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, dev_tty_init(c,n), dev_init(c,n,select), \
    (dev_type_map((*))) enodev, 0, D_TTY }

cdev_decl(log);
#define cdev_log_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    (dev_type_write((*))) enodev, dev_init(c,n,ioctl), \
    (dev_type_stop((*))) enodev, (dev_type_reset((*))) nullop, 0, \
    dev_init(c,n,select), (dev_type_map((*))) enodev, 0 }

dev_type_open(fdopen);
#define cdev_fd_init(c,n) { \
    dev_init(c,n,open), (dev_type_close((*))) enodev, \
    (dev_type_read((*))) enodev, (dev_type_write((*))) enodev, \
    (dev_type_ioctl((*))) enodev, (dev_type_stop((*))) enodev, \
    (dev_type_reset((*))) enodev, 0, (dev_type_select((*))) enodev, \
    (dev_type_map((*))) enodev, 0 }

cdev_decl(md);
cdev_decl(sd);
#include "uart.h"
cdev_decl(uart);
#include "fb.h"
cdev_decl(fb);
cdev_decl(fbtty);
#include "ulpi.h"
cdev_decl(ukbd);
cdev_decl(ums);
#include "aud.h"
#define audioctl audioctl
cdev_decl(aud);
#include "crypto.h"
cdev_decl(crypto);

#define cdev_crypto_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, seltrue, \
    (dev_type_map((*))) enodev, 0 }

#define cdev_aud_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, dev_init(c,n,select), \
    (dev_type_map((*))) enodev, 0 }

#define cdev_fb_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    dev_init(c,n,write), dev_init(c,n,ioctl), (dev_type_stop((*))) nullop, \
    (dev_type_reset((*))) nullop, 0, seltrue, dev_init(c,n,map), 0 }

#define cdev_hid_init(c,n) { \
    dev_init(c,n,open), dev_init(c,n,close), dev_init(c,n,read), \
    (dev_type_write((*))) enodev, dev_init(c,n,ioctl), \
    (dev_type_stop((*))) nullop, (dev_type_reset((*))) nullop, 0, \
    dev_init(c,n,select), (dev_type_map((*))) enodev, 0 }

struct cdevsw cdevsw[] = {
    cdev_cn_init(1, cn),            /* 0: virtual console */
    cdev_ctty_init(1, ctty),        /* 1: controlling terminal */
    cdev_mm_init(1, mm),            /* 2: /dev/{null,mem,kmem,zero} */
    cdev_swap_init(1, sw),          /* 3: /dev/drum */
    cdev_tty_init(NPTY, pts),       /* 4: pty slave */
    cdev_ptc_init(NPTY, ptc),       /* 5: pty master */
    cdev_log_init(1, log),          /* 6: /dev/klog */
    cdev_fd_init(1, fd),            /* 7: /dev/fd */
    cdev_notdef(),                  /* 8: */
    cdev_disk_init(NMD, md),        /* 9: raw memory ramdisk */
    cdev_disk_init(NSD, sd),        /* 10: raw USB mass storage disk */
    cdev_notdef(),                  /* 11 */
    cdev_notdef(),                  /* 12 */
    cdev_notdef(),                  /* 13 */
    cdev_notdef(),                  /* 14 */
    cdev_notdef(),                  /* 15 */
    cdev_notdef(),                  /* 16 */
    cdev_tty_init(NUART, uart),     /* 17: uart_pano console UART */
    cdev_fb_init(NFB, fb),          /* 18: /dev/fb0 framebuffer + blitter */
    cdev_tty_init(NFB, fbtty),      /* 19: /dev/ttyv0 VT100 fb console */
    cdev_hid_init(NULPI, ukbd),     /* 20: /dev/ukbd0 USB HID keyboard */
    cdev_hid_init(NULPI, ums),      /* 21: /dev/ums0 USB HID mouse */
    cdev_aud_init(NAUD, aud),       /* 22: /dev/dsp & /dev/mixer audio */
    cdev_crypto_init(NCRYPTO, crypto), /* 23: /dev/crypto hw crypto */
};

int nchrdev = sizeof(cdevsw) / sizeof(cdevsw[0]);
int mem_no = 2;
dev_t swapdev = makedev(1, 0);

int
iskmemdev(dev_t dev)
{
    return major(dev) == 2 && minor(dev) < 2;
}

int
iszerodev(dev_t dev)
{
    return major(dev) == 2 && minor(dev) == 12;
}

#define MAXDEV 24
static int chrtoblktbl[MAXDEV] = {
    NODEV, NODEV, NODEV, NODEV, NODEV, NODEV, NODEV, NODEV,
    NODEV, 0,     2,     NODEV, NODEV, NODEV, NODEV, NODEV,
    NODEV, NODEV, NODEV, NODEV, NODEV, NODEV, NODEV, NODEV,
};

dev_t
chrtoblk(dev_t dev)
{
    int blkmaj;

    if (major(dev) >= MAXDEV || (blkmaj = chrtoblktbl[major(dev)]) == NODEV)
        return NODEV;
    return makedev(blkmaj, minor(dev));
}
