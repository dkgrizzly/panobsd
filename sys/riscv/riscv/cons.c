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
#include <sys/proc.h>
#include <sys/systm.h>
#include <sys/buf.h>
#include <sys/ioctl.h>
#include <sys/tty.h>
#include <sys/file.h>
#include <sys/conf.h>

extern struct tty *constty;
extern int  uart_getc __P((dev_t));
extern void uart_putc __P((dev_t, int));
extern void uart_cninit __P((void));
extern void fbcon_putc __P((int));

dev_t cn_dev = makedev(17, 0);

void
consinit(void)
{
    uart_cninit();
}

int
cnopen(dev_t dev, int flag, int mode, struct proc *p)
{
    dev = cn_dev;
    return (*cdevsw[major(dev)].d_open)(dev, flag, mode, p);
}

int
cnclose(dev_t dev, int flag, int mode, struct proc *p)
{
    dev = cn_dev;
    return (*cdevsw[major(dev)].d_close)(dev, flag, mode, p);
}

int
cnread(dev_t dev, struct uio *uio, int flag)
{
    dev = cn_dev;
    return (*cdevsw[major(dev)].d_read)(dev, uio, flag);
}

int
cnwrite(dev_t dev, struct uio *uio, int flag)
{
    if (constty)
        return (*linesw[constty->t_line].l_write)(constty, uio, flag);
    dev = cn_dev;
    return (*cdevsw[major(dev)].d_write)(dev, uio, flag);
}

int
cnioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    int error;

    if (cmd == TIOCCONS && constty) {
        error = suser(p->p_ucred, NULL);
        if (error)
            return error;
        constty = NULL;
        return 0;
    }
    dev = cn_dev;
    return (*cdevsw[major(dev)].d_ioctl)(dev, cmd, data, flag, p);
}

int
cnselect(dev_t dev, int rw, struct proc *p)
{
    return ttselect(cn_dev, rw, p);
}

int
cngetc(void)
{
    return uart_getc(cn_dev);
}

void
cnputc(int c)
{
    if (c) {
        if (c == '\n')
            uart_putc(cn_dev, '\r');
        uart_putc(cn_dev, c);
        fbcon_putc(c);
    }
}
