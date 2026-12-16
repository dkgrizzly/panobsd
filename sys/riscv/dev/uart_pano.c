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
#include <sys/ioctl.h>
#include <sys/tty.h>
#include <sys/proc.h>
#include <sys/user.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/uio.h>
#include <sys/kernel.h>
#include <sys/syslog.h>

#include <machine/machConst.h>
#include <machine/cpu.h>
#include "uart.h"

#define UART_BUFSZ 256

struct tty uart_tty[NUART];
int uart_cnt = NUART;

static int uartparam __P((struct tty *, struct termios *));
static void uartstart __P((struct tty *));

void
uart_cninit(void)
{
    /* Wait for any active bootloader TX byte, leave baud at 115200 */
}

int
uart_getc(dev_t dev)
{
    while (PANO_UART_STATUS & PANO_UART_RX_EMPTY)
        ;
    return (int)(PANO_UART_DATA & 0xFFu);
}

void
uart_putc(dev_t dev, int c)
{
    while (PANO_UART_STATUS & PANO_UART_TX_FULL)
        ;
    PANO_UART_DATA = (unsigned char)c;
}

void
uart_pano_attach(int unit)
{
    if (unit != 0)
        return;
    printf("uart0 at 0x%08x irq 5 (115200 baud)\n", PANO_GPIO_BASE + 0x10u);
    PANO_IRQ_ENABLE |= PANO_IRQ_UART_RX;
}

static int
uartparam(struct tty *tp, struct termios *t)
{
    if (t->c_ispeed && t->c_ispeed != t->c_ospeed)
        return EINVAL;
    tp->t_ispeed = t->c_ispeed;
    tp->t_ospeed = t->c_ospeed;
    tp->t_cflag = t->c_cflag;
    return 0;
}

static void
uartstart(struct tty *tp)
{
    int c, s;

    s = spltty();
    if (tp->t_state & (TS_TIMEOUT | TS_BUSY | TS_TTSTOP))
        goto out;

    if (tp->t_outq.c_cc <= tp->t_lowat) {
        if (tp->t_state & TS_ASLEEP) {
            tp->t_state &= ~TS_ASLEEP;
            wakeup((caddr_t)&tp->t_outq);
        }
        selwakeup(&tp->t_wsel);
    }
    if (tp->t_outq.c_cc == 0)
        goto out;

    tp->t_state |= TS_BUSY;
    while (tp->t_outq.c_cc > 0) {
        while (PANO_UART_STATUS & PANO_UART_TX_FULL)
            ;
        c = getc(&tp->t_outq);
        PANO_UART_DATA = (unsigned char)c;
    }
    tp->t_state &= ~TS_BUSY;

    if (tp->t_outq.c_cc <= tp->t_lowat) {
        if (tp->t_state & TS_ASLEEP) {
            tp->t_state &= ~TS_ASLEEP;
            wakeup((caddr_t)&tp->t_outq);
        }
        selwakeup(&tp->t_wsel);
    }
out:
    splx(s);
}

int
uartopen(dev_t dev, int flag, int mode, struct proc *p)
{
    int unit = minor(dev);
    struct tty *tp = &uart_tty[unit];

    if (unit >= NUART)
        return ENXIO;

    if (!tp->t_rawq.c_cs)
        clalloc(&tp->t_rawq, UART_BUFSZ, 1);
    if (!tp->t_canq.c_cs)
        clalloc(&tp->t_canq, UART_BUFSZ, 1);
    if (!tp->t_outq.c_cs)
        clalloc(&tp->t_outq, UART_BUFSZ, 0);

    tp->t_oproc = uartstart;
    tp->t_param = uartparam;
    tp->t_dev = dev;

    if (!(tp->t_state & TS_ISOPEN)) {
        tp->t_state |= TS_WOPEN;
        ttychars(tp);
        if (tp->t_ispeed == 0) {
            tp->t_iflag = TTYDEF_IFLAG;
            tp->t_oflag = TTYDEF_OFLAG;
            tp->t_cflag = CS8 | CREAD | CLOCAL;
            tp->t_lflag = TTYDEF_LFLAG;
            tp->t_ispeed = 115200;
            tp->t_ospeed = 115200;
        }
        uartparam(tp, &tp->t_termios);
        tp->t_hiwat = UART_BUFSZ - 1;
        tp->t_lowat = UART_BUFSZ / 8;
        tp->t_state |= TS_CARR_ON;
    } else if ((tp->t_state & TS_XCLUDE) && p->p_ucred->cr_uid != 0) {
        return EBUSY;
    }

    return (*linesw[tp->t_line].l_open)(dev, tp);
}

int
uartclose(dev_t dev, int flag, int mode, struct proc *p)
{
    struct tty *tp = &uart_tty[minor(dev)];

    (*linesw[tp->t_line].l_close)(tp, flag);
    return ttyclose(tp);
}

int
uartread(dev_t dev, struct uio *uio, int flag)
{
    struct tty *tp = &uart_tty[minor(dev)];
    return (*linesw[tp->t_line].l_read)(tp, uio, flag);
}

int
uartwrite(dev_t dev, struct uio *uio, int flag)
{
    struct tty *tp = &uart_tty[minor(dev)];
    return (*linesw[tp->t_line].l_write)(tp, uio, flag);
}

int
uartioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    struct tty *tp = &uart_tty[minor(dev)];
    int error;

    error = (*linesw[tp->t_line].l_ioctl)(tp, cmd, data, flag, p);
    if (error >= 0)
        return error;
    error = ttioctl(tp, cmd, data, flag);
    if (error >= 0)
        return error;
    return ENOTTY;
}

int
uartstop(struct tty *tp, int flag)
{
    int s = spltty();
    if (tp->t_state & TS_BUSY) {
        if (!(tp->t_state & TS_TTSTOP))
            tp->t_state |= TS_FLUSH;
    }
    splx(s);
    return 0;
}

void
uart_pano_intr(int unit)
{
    struct tty *tp = &uart_tty[unit];

    while (!(PANO_UART_STATUS & PANO_UART_RX_EMPTY)) {
        int c = (int)(PANO_UART_DATA & 0xFFu);
        if (tp->t_state & TS_ISOPEN)
            (*linesw[tp->t_line].l_rint)(c, tp);
    }
}
