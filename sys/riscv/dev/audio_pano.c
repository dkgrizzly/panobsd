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
#include <sys/systm.h>
#include <sys/conf.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/vnode.h>
#include <sys/proc.h>
#include <sys/uio.h>
#include <sys/select.h>
#include <sys/kernel.h>
#include <sys/errno.h>

#include <machine/machConst.h>
#include <machine/soundcard.h>
#include <machine/cpu.h>
#include "aud.h"

#define WM8750_I2C_ADDR_WR  0x34u

#define WM_R0_LINVOL        0x00u
#define WM_R1_RINVOL        0x01u
#define WM_R2_LOUT1_VOL     0x02u
#define WM_R3_ROUT1_VOL     0x03u
#define WM_R5_ADC_DAC_CTRL  0x05u
#define WM_R7_IFACE         0x07u
#define WM_R8_SAMPLE_RATE   0x08u
#define WM_R10_LDAC_VOL     0x0Au
#define WM_R11_RDAC_VOL     0x0Bu
#define WM_R12_BASS         0x0Cu
#define WM_R13_TREBLE       0x0Du
#define WM_R15_RESET        0x0Fu
#define WM_R23_ADD1         0x17u
#define WM_R24_ADD2         0x18u
#define WM_R25_PWR1         0x19u
#define WM_R26_PWR2         0x1Au
#define WM_R34_LMIX1        0x22u
#define WM_R37_RMIX2        0x25u
#define WM_R40_LOUT2_VOL    0x28u
#define WM_R41_ROUT2_VOL    0x29u

#define AUD_RING_WORDS      4096u
#define AUD_RING_BYTES      (AUD_RING_WORDS * 4u)
#define AUD_RING_MASK       (AUD_RING_BYTES - 1u)
#define AUD_FRAG_SIZE       1024u
#define AUD_RING_MARGIN     512u
#define AUD_SYNC_UND_LEAD   64u

static u_int32_t aud_dma_ring[AUD_RING_WORDS] __attribute__((aligned(16)));

static const u_int8_t wm8750_vol_lut[101] = {
    0x00u, 0x37u, 0x41u, 0x46u, 0x4Bu, 0x4Eu, 0x50u, 0x53u, 0x55u, 0x56u,
    0x58u, 0x59u, 0x5Au, 0x5Cu, 0x5Du, 0x5Eu, 0x5Fu, 0x5Fu, 0x60u, 0x61u,
    0x62u, 0x62u, 0x63u, 0x64u, 0x64u, 0x65u, 0x66u, 0x66u, 0x67u, 0x67u,
    0x68u, 0x68u, 0x69u, 0x69u, 0x69u, 0x6Au, 0x6Au, 0x6Bu, 0x6Bu, 0x6Bu,
    0x6Cu, 0x6Cu, 0x6Cu, 0x6Du, 0x6Du, 0x6Du, 0x6Eu, 0x6Eu, 0x6Eu, 0x6Fu,
    0x6Fu, 0x6Fu, 0x70u, 0x70u, 0x70u, 0x70u, 0x71u, 0x71u, 0x71u, 0x71u,
    0x72u, 0x72u, 0x72u, 0x72u, 0x73u, 0x73u, 0x73u, 0x73u, 0x73u, 0x74u,
    0x74u, 0x74u, 0x74u, 0x74u, 0x75u, 0x75u, 0x75u, 0x75u, 0x75u, 0x76u,
    0x76u, 0x76u, 0x76u, 0x76u, 0x76u, 0x77u, 0x77u, 0x77u, 0x77u, 0x77u,
    0x77u, 0x78u, 0x78u, 0x78u, 0x78u, 0x78u, 0x78u, 0x79u, 0x79u, 0x79u,
    0x79u
};

static struct {
    int             attached;
    int             dsp_open;
    int             nonblock;
    int             running;
    int             wm8750_ok;

    volatile u_int32_t *ring_nc;
    u_int32_t       ring_phys_off;

    u_int32_t       rd_off;
    u_int32_t       wr_off;
    u_int32_t       ring_used;
    u_int32_t       start_frames;
    u_int32_t       written_hw_frames;
    u_int32_t       irq_count;

    int             user_fmt;
    int             user_channels;
    int             user_speed;
    int             hw_rate;
    int             hw_rep;
    int             hw_24bit;

    u_int8_t        vol_l;
    u_int8_t        vol_r;
    u_int8_t        pcm_l;
    u_int8_t        pcm_r;
    u_int8_t        bass;
    u_int8_t        treble;
    int             route;

    struct selinfo  wsel;
} aud_sc;

static int
aud_i2c_wait(void)
{
    u_int32_t t0 = PANO_TIME_US_LO;

    while (PANO_AUD_I2C_STATUS & PANO_I2C_STAT_BUSY) {
        if ((u_int32_t)(PANO_TIME_US_LO - t0) > 20000u)
            return -1;
    }
    return 0;
}

static int
aud_i2c_op(u_int32_t cmd)
{
    if (aud_i2c_wait() < 0)
        return -1;
    PANO_AUD_I2C_CMD = cmd;
    return aud_i2c_wait();
}

static int
wm8750_write_reg(u_int8_t reg, u_int16_t val9)
{
    u_int8_t b0 = (u_int8_t)(((reg & 0x7Fu) << 1) | ((val9 >> 8) & 1u));
    u_int8_t b1 = (u_int8_t)(val9 & 0xFFu);

    if (aud_i2c_op(PANO_I2C_OP_START) < 0)
        return -1;
    if (aud_i2c_op(PANO_I2C_OP_WRITE | WM8750_I2C_ADDR_WR) < 0 ||
        (PANO_AUD_I2C_STATUS & PANO_I2C_STAT_ACK_ERR)) {
        (void)aud_i2c_op(PANO_I2C_OP_STOP);
        return -2;
    }
    if (aud_i2c_op(PANO_I2C_OP_WRITE | b0) < 0 ||
        (PANO_AUD_I2C_STATUS & PANO_I2C_STAT_ACK_ERR)) {
        (void)aud_i2c_op(PANO_I2C_OP_STOP);
        return -3;
    }
    if (aud_i2c_op(PANO_I2C_OP_WRITE | b1) < 0 ||
        (PANO_AUD_I2C_STATUS & PANO_I2C_STAT_ACK_ERR)) {
        (void)aud_i2c_op(PANO_I2C_OP_STOP);
        return -4;
    }
    if (aud_i2c_op(PANO_I2C_OP_STOP) < 0)
        return -5;
    return 0;
}

static int
wm8750_apply_volumes(void)
{
    u_int16_t cl = 0x100u | (u_int16_t)wm8750_vol_lut[aud_sc.vol_l <= 100u ? aud_sc.vol_l : 100u];
    u_int16_t cr = 0x100u | (u_int16_t)wm8750_vol_lut[aud_sc.vol_r <= 100u ? aud_sc.vol_r : 100u];
    u_int16_t out1_l = (aud_sc.route == PANO_AUD_ROUTE_SPEAKER) ? 0x100u : cl;
    u_int16_t out1_r = (aud_sc.route == PANO_AUD_ROUTE_SPEAKER) ? 0x100u : cr;
    u_int16_t out2_l = (aud_sc.route == PANO_AUD_ROUTE_HEADPHONE) ? 0x100u : cl;
    u_int16_t out2_r = (aud_sc.route == PANO_AUD_ROUTE_HEADPHONE) ? 0x100u : cr;
    int rc = 0;

    if (!aud_sc.wm8750_ok)
        return 0;
    rc |= wm8750_write_reg(WM_R2_LOUT1_VOL, out1_l);
    rc |= wm8750_write_reg(WM_R3_ROUT1_VOL, out1_r);
    rc |= wm8750_write_reg(WM_R40_LOUT2_VOL, out2_l);
    rc |= wm8750_write_reg(WM_R41_ROUT2_VOL, out2_r);
    return (rc == 0) ? 0 : -1;
}

static int
wm8750_apply_pcm(void)
{
    u_int16_t dl = (aud_sc.pcm_l == 0) ? 0x100u : (0x100u | (u_int16_t)(155u + (aud_sc.pcm_l > 100u ? 100u : aud_sc.pcm_l)));
    u_int16_t dr = (aud_sc.pcm_r == 0) ? 0x100u : (0x100u | (u_int16_t)(155u + (aud_sc.pcm_r > 100u ? 100u : aud_sc.pcm_r)));
    int rc = 0;

    if (!aud_sc.wm8750_ok)
        return 0;
    rc |= wm8750_write_reg(WM_R10_LDAC_VOL, dl);
    rc |= wm8750_write_reg(WM_R11_RDAC_VOL, dr);
    return (rc == 0) ? 0 : -1;
}

static u_int16_t
wm8750_eq_pct_to_reg(u_int8_t pct)
{
    int code;

    if (pct >= 47u && pct <= 53u)
        return 0x0Fu; /* Flat / bypass */
    /* Map 0..100 -> -6..+9 dB -> codes 10..0 */
    code = 10 - (((int)pct * 10 + 50) / 100);
    if (code < 0) code = 0;
    if (code > 10) code = 10;
    return (u_int16_t)code;
}

static int
wm8750_apply_eq(void)
{
    int rc = 0;

    if (!aud_sc.wm8750_ok)
        return 0;
    rc |= wm8750_write_reg(WM_R12_BASS, wm8750_eq_pct_to_reg(aud_sc.bass));
    rc |= wm8750_write_reg(WM_R13_TREBLE, wm8750_eq_pct_to_reg(aud_sc.treble));
    return (rc == 0) ? 0 : -1;
}

static int
wm8750_apply_route(int route)
{
    u_int16_t pwr2 = 0x180u;
    u_int16_t add2 = 0x010u; /* ROUT2INV=1 for BTL speaker */
    int rc = 0;

    aud_sc.route = route;
    if (!aud_sc.wm8750_ok)
        return 0;

    if (route == PANO_AUD_ROUTE_SPEAKER) {
        rc |= wm8750_write_reg(WM_R2_LOUT1_VOL, 0x100u);
        rc |= wm8750_write_reg(WM_R3_ROUT1_VOL, 0x100u);
    } else if (route == PANO_AUD_ROUTE_HEADPHONE) {
        rc |= wm8750_write_reg(WM_R40_LOUT2_VOL, 0x100u);
        rc |= wm8750_write_reg(WM_R41_ROUT2_VOL, 0x100u);
    }

    switch (route) {
    case PANO_AUD_ROUTE_AUTO_HP:
        pwr2 |= 0x078u;
        add2 |= 0x040u;
        break;
    case PANO_AUD_ROUTE_HEADPHONE:
        pwr2 |= 0x060u;
        break;
    case PANO_AUD_ROUTE_SPEAKER:
        pwr2 |= 0x018u;
        break;
    case PANO_AUD_ROUTE_BOTH:
    default:
        pwr2 |= 0x078u;
        break;
    }
    rc |= wm8750_write_reg(WM_R24_ADD2, add2);
    rc |= wm8750_write_reg(WM_R26_PWR2, pwr2);
    rc |= wm8750_apply_volumes();
    return (rc == 0) ? 0 : -1;
}

static void
wm8750_apply_rate(int hw_rate, int is_24b)
{
    u_int16_t sr_reg;
    u_int16_t iface;

    /* Select G2 MCLK mux: 0x3243CA -> 44.1/88.2 kHz, else -> 48/96 kHz */
    if (hw_rate == 44100 || hw_rate == 88200)
        PANO_IDT_WORD = 0x3243CAu;
    else
        PANO_IDT_WORD = 0x000000u;

    if (!aud_sc.wm8750_ok)
        return;

    iface = 0x002u | (is_24b ? (2u << 2) : 0u);
    switch (hw_rate) {
    case 44100: sr_reg = (0x10u << 1); break;
    case 88200: sr_reg = (0x1Eu << 1); break;
    case 96000: sr_reg = (0x0Eu << 1); break;
    case 48000:
    default:    sr_reg = (0x00u << 1); break;
    }
    (void)wm8750_write_reg(WM_R7_IFACE, iface);
    (void)wm8750_write_reg(WM_R8_SAMPLE_RATE, sr_reg);
}

static void
wm8750_probe_init(void)
{
    int rc;

    PANO_AUD_I2C_CTRL = 124u; /* ~100 kHz I2C @ 50 MHz SoC */
    rc = wm8750_write_reg(WM_R15_RESET, 0x000u);
    if (rc < 0) {
        aud_sc.wm8750_ok = 0;
        return;
    }
    aud_sc.wm8750_ok = 1;
    rc |= wm8750_write_reg(WM_R25_PWR1, 0x0C0u);
    rc |= wm8750_write_reg(WM_R23_ADD1, 0x1C1u);
    rc |= wm8750_apply_route(aud_sc.route);
    wm8750_apply_rate(aud_sc.hw_rate, aud_sc.hw_24bit);
    rc |= wm8750_write_reg(WM_R34_LMIX1, 0x100u);
    rc |= wm8750_write_reg(WM_R37_RMIX2, 0x100u);
    rc |= wm8750_apply_pcm();
    rc |= wm8750_apply_eq();
    rc |= wm8750_apply_volumes();
    rc |= wm8750_write_reg(WM_R5_ADC_DAC_CTRL, 0x000u);
    if (rc != 0)
        aud_sc.wm8750_ok = 0;
}

static void
aud_configure_speed(int req_hz)
{
    /* Nearest supported WM8750 family base rate + integer zero-order-hold factor */
    if (req_hz <= 10000) {
        aud_sc.user_speed = 8000;  aud_sc.hw_rate = 48000; aud_sc.hw_rep = 6;
    } else if (req_hz <= 13500) {
        aud_sc.user_speed = 11025; aud_sc.hw_rate = 44100; aud_sc.hw_rep = 4;
    } else if (req_hz <= 19000) {
        aud_sc.user_speed = 16000; aud_sc.hw_rate = 48000; aud_sc.hw_rep = 3;
    } else if (req_hz <= 23000) {
        aud_sc.user_speed = 22050; aud_sc.hw_rate = 44100; aud_sc.hw_rep = 2;
    } else if (req_hz <= 34000) {
        aud_sc.user_speed = 24000; aud_sc.hw_rate = 48000; aud_sc.hw_rep = 2;
    } else if (req_hz <= 46000) {
        aud_sc.user_speed = 44100; aud_sc.hw_rate = 44100; aud_sc.hw_rep = 1;
    } else if (req_hz <= 68000) {
        aud_sc.user_speed = 48000; aud_sc.hw_rate = 48000; aud_sc.hw_rep = 1;
    } else if (req_hz <= 92000) {
        aud_sc.user_speed = 88200; aud_sc.hw_rate = 88200; aud_sc.hw_rep = 1;
    } else {
        aud_sc.user_speed = 96000; aud_sc.hw_rate = 96000; aud_sc.hw_rep = 1;
    }
    wm8750_apply_rate(aud_sc.hw_rate, aud_sc.hw_24bit);
}

static void
aud_ring_zero_all(void)
{
    u_int32_t i;

    for (i = 0; i < AUD_RING_WORDS; i++)
        aud_sc.ring_nc[i] = 0u;
    aud_sc.rd_off = 0u;
    aud_sc.wr_off = 0u;
    aud_sc.ring_used = 0u;
}

static void
aud_stop_hw(void)
{
    PANO_AUD_CTRL = PANO_AUD_CTRL_FIFO_CLR;
    PANO_AUD_IRQ_STAT = PANO_AUD_IRQ_HALF | PANO_AUD_IRQ_WRAP | PANO_AUD_IRQ_UNDERRUN;
    aud_sc.running = 0;
    aud_sc.start_frames = PANO_AUD_FRAMES;
    aud_sc.written_hw_frames = 0u;
    aud_ring_zero_all();
}

/* Must be called at splimp(). Advances rd_off and zeroes consumed ring memory. */
static void
aud_sync_rd(void)
{
    u_int32_t cur_rd, delta, pos, words, i;

    if (!aud_sc.running)
        return;

    cur_rd = PANO_AUD_DMA_RD_OFF & AUD_RING_MASK;
    cur_rd &= ~0x0Fu;
    delta = (cur_rd - aud_sc.rd_off) & AUD_RING_MASK;
    if (delta == 0u)
        return;

    words = delta >> 2;
    pos = aud_sc.rd_off >> 2;
    for (i = 0; i < words; i++) {
        aud_sc.ring_nc[pos] = 0u;
        pos = (pos + 1u) & (AUD_RING_WORDS - 1u);
    }

    aud_sc.rd_off = cur_rd;
    if (delta >= aud_sc.ring_used) {
        aud_sc.ring_used = 0u;
        aud_sc.wr_off = cur_rd;
    } else {
        aud_sc.ring_used -= delta;
    }
}

static void
aud_start_hw(void)
{
    u_int32_t ctrl;

    if (aud_sc.running)
        return;

    PANO_AUD_CTRL = PANO_AUD_CTRL_FIFO_CLR;
    PANO_AUD_IRQ_STAT = PANO_AUD_IRQ_HALF | PANO_AUD_IRQ_WRAP | PANO_AUD_IRQ_UNDERRUN;
    PANO_AUD_PEAK_LR = 1u;
    PANO_AUD_DMA_BASE = aud_sc.ring_phys_off;
    PANO_AUD_DMA_LEN  = AUD_RING_BYTES;
    aud_sc.start_frames = PANO_AUD_FRAMES;

    ctrl = PANO_AUD_CTRL_TX_EN | PANO_AUD_CTRL_DMA_EN |
           PANO_AUD_CTRL_IRQ_HALF | PANO_AUD_CTRL_IRQ_WRAP | PANO_AUD_CTRL_IRQ_UND;
    if (aud_sc.hw_24bit)
        ctrl |= PANO_AUD_CTRL_FMT_24B;
    if (aud_sc.hw_rate >= 80000)
        ctrl |= PANO_AUD_CTRL_RATE_2X;
    PANO_AUD_CTRL = ctrl;
    aud_sc.running = 1;
}

static u_int32_t
aud_hw_played_frames(void)
{
    if (!aud_sc.running)
        return 0u;
    return PANO_AUD_FRAMES - aud_sc.start_frames;
}

static void
aud_ring_push_s16_frame(u_int32_t packed_lr)
{
    int r;

    for (r = 0; r < aud_sc.hw_rep; r++) {
        aud_sc.ring_nc[aud_sc.wr_off >> 2] = packed_lr;
        aud_sc.wr_off = (aud_sc.wr_off + 4u) & AUD_RING_MASK;
        aud_sc.ring_used += 4u;
        aud_sc.written_hw_frames++;
    }
}

static void
aud_ring_push_24b_frame(u_int32_t left24, u_int32_t right24)
{
    int r;

    left24 &= 0x00FFFFFFu;
    right24 &= 0x00FFFFFFu;
    for (r = 0; r < aud_sc.hw_rep; r++) {
        aud_sc.ring_nc[aud_sc.wr_off >> 2] = left24;
        aud_sc.wr_off = (aud_sc.wr_off + 4u) & AUD_RING_MASK;
        aud_sc.ring_nc[aud_sc.wr_off >> 2] = right24;
        aud_sc.wr_off = (aud_sc.wr_off + 4u) & AUD_RING_MASK;
        aud_sc.ring_used += 8u;
        aud_sc.written_hw_frames++;
    }
}

static int
aud_sync_drain(int max_ticks)
{
    int s, waited = 0;

    s = splimp();
    if (aud_sc.running) {
        while (waited < max_ticks) {
            u_int32_t played = aud_hw_played_frames();
            aud_sync_rd();
            if (played >= aud_sc.written_hw_frames)
                break;
            (void)tsleep((caddr_t)&aud_sc, PZERO | PCATCH, "audsync", 1);
            waited++;
        }
        aud_stop_hw();
    }
    splx(s);
    return 0;
}

void
audio_pano_attach(int unit)
{
    if (unit != 0 || PANO_IS_G1())
        return;

    bzero(&aud_sc, sizeof(aud_sc));
    aud_sc.ring_phys_off = (u_int32_t)(KSEG0_TO_PHYS((vm_offset_t)aud_dma_ring) - DRAM_PHYS_BASE);
    aud_sc.ring_nc       = (volatile u_int32_t *)PHYS_TO_KSEG1(KSEG0_TO_PHYS((vm_offset_t)aud_dma_ring));
    aud_sc.user_fmt      = AFMT_S16_LE;
    aud_sc.user_channels = 2;
    aud_sc.user_speed    = 48000;
    aud_sc.hw_rate       = 48000;
    aud_sc.hw_rep        = 1;
    aud_sc.vol_l         = 75u;
    aud_sc.vol_r         = 75u;
    aud_sc.pcm_l         = 100u;
    aud_sc.pcm_r         = 100u;
    aud_sc.bass          = 50u;
    aud_sc.treble        = 50u;
    aud_sc.route         = PANO_AUD_ROUTE_BOTH;

    aud_stop_hw();
    wm8750_probe_init();
    PANO_IRQ_ENABLE |= PANO_IRQ_AUD;
    aud_sc.attached = 1;

    printf("audio0 at 0x%08x irq 1 (WM8750 %s, 16-bit/24-bit I2S DMA)\n",
        PANO_AUD_I2S_BASE, aud_sc.wm8750_ok ? "detected" : "sim/passive");
}

void
audio_pano_intr(int unit)
{
    u_int32_t st;
    (void)unit;

    st = PANO_AUD_IRQ_STAT;
    if (st)
        PANO_AUD_IRQ_STAT = st;
    aud_sc.irq_count++;

    aud_sync_rd();
    wakeup((caddr_t)&aud_sc);
    selwakeup(&aud_sc.wsel);
}

int
audopen(dev_t dev, int flag, int mode, struct proc *p)
{
    int min = minor(dev);
    int s;
    (void)mode;
    (void)p;

    if (!aud_sc.attached || min > 1)
        return ENXIO;
    if (min == 1)
        return 0; /* /dev/mixer allows concurrent opens */

    s = splimp();
    if (aud_sc.dsp_open) {
        splx(s);
        return EBUSY;
    }
    aud_sc.dsp_open = 1;
    aud_sc.nonblock = (flag & (IO_NDELAY | FNONBLOCK)) ? 1 : 0;
    aud_sc.user_fmt = AFMT_S16_LE;
    aud_sc.user_channels = 2;
    aud_sc.hw_24bit = 0;
    PANO_AUD_PEAK_LR = 1u;
    aud_stop_hw();
    aud_configure_speed(48000);
    PANO_IRQ_ENABLE |= PANO_IRQ_AUD;
    splx(s);
    return 0;
}

int
audclose(dev_t dev, int flag, int mode, struct proc *p)
{
    int min = minor(dev);
    int s;
    (void)flag;
    (void)mode;
    (void)p;

    if (min == 1)
        return 0;
    if (min != 0)
        return ENXIO;

    (void)aud_sync_drain((hz > 0) ? (hz / 2) : 50);
    s = splimp();
    aud_stop_hw();
    aud_sc.dsp_open = 0;
    splx(s);
    return 0;
}

int
audread(dev_t dev, struct uio *uio, int flag)
{
    (void)dev;
    (void)uio;
    (void)flag;
    return ENODEV;
}

static u_int32_t
aud_user_frame_bytes(void)
{
    u_int32_t bps;

    if (aud_sc.user_fmt == AFMT_U8)
        bps = 1u;
    else if (aud_sc.user_fmt == AFMT_S24_LE || aud_sc.user_fmt == AFMT_S32_LE)
        bps = 4u;
    else
        bps = 2u;
    return bps * (u_int32_t)aud_sc.user_channels;
}

static u_int32_t
aud_hw_frame_bytes(void)
{
    return aud_sc.hw_24bit ? 8u : 4u;
}

int
audwrite(dev_t dev, struct uio *uio, int flag)
{
    static u_int8_t kbuf[AUD_FRAG_SIZE];
    u_int32_t uframe_bytes, hframe_bytes, max_hw_per_uframe;
    int s, error = 0;

    if (minor(dev) != 0 || !aud_sc.attached)
        return ENXIO;

    uframe_bytes = aud_user_frame_bytes();
    hframe_bytes = aud_hw_frame_bytes();
    max_hw_per_uframe = hframe_bytes * (u_int32_t)aud_sc.hw_rep;

    while (uio->uio_resid >= (int)uframe_bytes) {
        u_int32_t space, max_frames_fit, chunk_frames, chunk_bytes, i;

        s = splimp();
        aud_sync_rd();
        if (aud_sc.running && aud_sc.ring_used == 0u) {
            aud_sc.wr_off = (aud_sc.rd_off + AUD_SYNC_UND_LEAD) & AUD_RING_MASK;
            aud_sc.ring_used = AUD_SYNC_UND_LEAD;
        }
        space = (AUD_RING_BYTES > AUD_RING_MARGIN + aud_sc.ring_used) ?
                (AUD_RING_BYTES - AUD_RING_MARGIN - aud_sc.ring_used) : 0u;
        max_frames_fit = space / max_hw_per_uframe;
        if (max_frames_fit == 0u) {
            if (aud_sc.nonblock || (flag & (IO_NDELAY | FNONBLOCK))) {
                splx(s);
                return (uio->uio_offset > 0) ? 0 : EWOULDBLOCK;
            }
            error = tsleep((caddr_t)&aud_sc, PZERO | PCATCH, "audwr", (hz > 10) ? (hz / 10) : 2);
            splx(s);
            if (error == EWOULDBLOCK)
                continue;
            if (error)
                return error;
            continue;
        }
        splx(s);

        chunk_frames = (u_int32_t)uio->uio_resid / uframe_bytes;
        if (chunk_frames > max_frames_fit)
            chunk_frames = max_frames_fit;
        if (chunk_frames > (AUD_FRAG_SIZE / uframe_bytes))
            chunk_frames = AUD_FRAG_SIZE / uframe_bytes;
        chunk_bytes = chunk_frames * uframe_bytes;

        error = uiomove((caddr_t)kbuf, (int)chunk_bytes, uio);
        if (error)
            return error;

        s = splimp();
        aud_sync_rd();
        for (i = 0; i < chunk_frames; i++) {
            const u_int8_t *fp = kbuf + i * uframe_bytes;

            if (aud_sc.hw_24bit) {
                int32_t l32, r32;
                if (aud_sc.user_channels == 1) {
                    l32 = (int32_t)((u_int32_t)fp[0] | ((u_int32_t)fp[1] << 8) |
                          ((u_int32_t)fp[2] << 16) | ((u_int32_t)fp[3] << 24));
                    r32 = l32;
                } else {
                    l32 = (int32_t)((u_int32_t)fp[0] | ((u_int32_t)fp[1] << 8) |
                          ((u_int32_t)fp[2] << 16) | ((u_int32_t)fp[3] << 24));
                    r32 = (int32_t)((u_int32_t)fp[4] | ((u_int32_t)fp[5] << 8) |
                          ((u_int32_t)fp[6] << 16) | ((u_int32_t)fp[7] << 24));
                }
                if (aud_sc.user_fmt == AFMT_S32_LE) {
                    l32 >>= 8;
                    r32 >>= 8;
                }
                aud_ring_push_24b_frame((u_int32_t)l32, (u_int32_t)r32);
            } else {
                u_int16_t l16, r16;
                if (aud_sc.user_fmt == AFMT_U8) {
                    int16_t s0 = (int16_t)(((int)fp[0] - 128) << 8);
                    int16_t s1 = (aud_sc.user_channels == 1) ? s0 : (int16_t)(((int)fp[1] - 128) << 8);
                    l16 = (u_int16_t)s0;
                    r16 = (u_int16_t)s1;
                } else {
                    l16 = (u_int16_t)((u_int16_t)fp[0] | ((u_int16_t)fp[1] << 8));
                    r16 = (aud_sc.user_channels == 1) ? l16 :
                          (u_int16_t)((u_int16_t)fp[2] | ((u_int16_t)fp[3] << 8));
                }
                aud_ring_push_s16_frame((u_int32_t)l16 | ((u_int32_t)r16 << 16));
            }
        }
        if (!aud_sc.running && aud_sc.ring_used >= 256u)
            aud_start_hw();
        splx(s);
    }

    return 0;
}

static int
mixer_ioctl(u_long cmd, caddr_t data)
{
    int *ip = (int *)data;
    int l, r;

    switch (cmd) {
    case SOUND_MIXER_READ_DEVMASK:
        *ip = SOUND_MASK_VOLUME | SOUND_MASK_PCM | SOUND_MASK_BASS | SOUND_MASK_TREBLE;
        return 0;
    case SOUND_MIXER_READ_STEREODEVS:
        *ip = SOUND_MASK_VOLUME | SOUND_MASK_PCM;
        return 0;
    case SOUND_MIXER_READ_RECMASK:
    case SOUND_MIXER_READ_CAPS:
        *ip = 0;
        return 0;
    case SOUND_MIXER_READ_VOLUME:
        *ip = (int)aud_sc.vol_l | ((int)aud_sc.vol_r << 8);
        return 0;
    case SOUND_MIXER_WRITE_VOLUME:
        l = *ip & 0x7F;
        r = (*ip >> 8) & 0x7F;
        if ((*ip & ~0x7F) == 0)
            r = l;
        if (l > 100) l = 100;
        if (r > 100) r = 100;
        aud_sc.vol_l = (u_int8_t)l;
        aud_sc.vol_r = (u_int8_t)r;
        (void)wm8750_apply_volumes();
        *ip = (int)aud_sc.vol_l | ((int)aud_sc.vol_r << 8);
        return 0;
    case SOUND_MIXER_READ_PCM:
        *ip = (int)aud_sc.pcm_l | ((int)aud_sc.pcm_r << 8);
        return 0;
    case SOUND_MIXER_WRITE_PCM:
        l = *ip & 0x7F;
        r = (*ip >> 8) & 0x7F;
        if ((*ip & ~0x7F) == 0)
            r = l;
        if (l > 100) l = 100;
        if (r > 100) r = 100;
        aud_sc.pcm_l = (u_int8_t)l;
        aud_sc.pcm_r = (u_int8_t)r;
        (void)wm8750_apply_pcm();
        *ip = (int)aud_sc.pcm_l | ((int)aud_sc.pcm_r << 8);
        return 0;
    case SOUND_MIXER_READ_BASS:
        *ip = (int)aud_sc.bass | ((int)aud_sc.bass << 8);
        return 0;
    case SOUND_MIXER_WRITE_BASS:
        l = *ip & 0x7F;
        if (l > 100) l = 100;
        aud_sc.bass = (u_int8_t)l;
        (void)wm8750_apply_eq();
        *ip = (int)aud_sc.bass | ((int)aud_sc.bass << 8);
        return 0;
    case SOUND_MIXER_READ_TREBLE:
        *ip = (int)aud_sc.treble | ((int)aud_sc.treble << 8);
        return 0;
    case SOUND_MIXER_WRITE_TREBLE:
        l = *ip & 0x7F;
        if (l > 100) l = 100;
        aud_sc.treble = (u_int8_t)l;
        (void)wm8750_apply_eq();
        *ip = (int)aud_sc.treble | ((int)aud_sc.treble << 8);
        return 0;
    case PANO_AUD_SET_ROUTE:
        if (*ip < PANO_AUD_ROUTE_BOTH || *ip > PANO_AUD_ROUTE_AUTO_HP)
            return EINVAL;
        (void)wm8750_apply_route(*ip);
        return 0;
    case PANO_AUD_GET_ROUTE:
        *ip = aud_sc.route;
        return 0;
    case PANO_AUD_GET_STATS: {
        struct pano_audio_stats *st = (struct pano_audio_stats *)data;
        u_int32_t pk = PANO_AUD_PEAK_LR;
        st->frames     = PANO_AUD_FRAMES;
        st->underruns  = PANO_AUD_UNDERRUNS;
        st->fifo_level = PANO_AUD_STATUS & 0x7FFu;
        st->dma_rd_off = PANO_AUD_DMA_RD_OFF;
        st->irq_count  = aud_sc.irq_count;
        st->peak_l     = (u_int16_t)(pk & 0xFFFFu);
        st->peak_r     = (u_int16_t)(pk >> 16);
        st->wm8750_ok  = (u_int16_t)aud_sc.wm8750_ok;
        st->running    = (u_int16_t)aud_sc.running;
        return 0;
    }
    default:
        return ENOTTY;
    }
}

int
audioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    int min = minor(dev);
    int *ip = (int *)data;
    int s;
    (void)flag;
    (void)p;

    if (!aud_sc.attached)
        return ENXIO;
    if (min == 1 || IOCGROUP(cmd) == 'M' || IOCGROUP(cmd) == 'A')
        return mixer_ioctl(cmd, data);
    if (min != 0)
        return ENXIO;

    switch (cmd) {
    case SNDCTL_DSP_RESET:
        s = splimp();
        aud_stop_hw();
        splx(s);
        return 0;

    case SNDCTL_DSP_POST:
        s = splimp();
        if (!aud_sc.running && aud_sc.ring_used > 0u)
            aud_start_hw();
        splx(s);
        return 0;

    case SNDCTL_DSP_SYNC:
        s = splimp();
        if (!aud_sc.running && aud_sc.ring_used > 0u)
            aud_start_hw();
        splx(s);
        return aud_sync_drain((hz > 0) ? (hz * 2) : 200);

    case SNDCTL_DSP_GETFMTS:
        *ip = AFMT_S16_LE | AFMT_U8 | AFMT_S24_LE | AFMT_S32_LE;
        return 0;

    case SNDCTL_DSP_SETFMT:
        if (*ip == AFMT_QUERY) {
            *ip = aud_sc.user_fmt;
            return 0;
        }
        s = splimp();
        if (*ip == AFMT_S16_LE || *ip == AFMT_U8) {
            aud_sc.user_fmt = *ip;
            aud_sc.hw_24bit = 0;
        } else if (*ip == AFMT_S24_LE || *ip == AFMT_S32_LE) {
            aud_sc.user_fmt = *ip;
            aud_sc.hw_24bit = 1;
        } else {
            aud_sc.user_fmt = AFMT_S16_LE;
            aud_sc.hw_24bit = 0;
        }
        wm8750_apply_rate(aud_sc.hw_rate, aud_sc.hw_24bit);
        splx(s);
        *ip = aud_sc.user_fmt;
        return 0;

    case SNDCTL_DSP_SPEED:
        if (*ip > 0) {
            s = splimp();
            aud_configure_speed(*ip);
            splx(s);
        }
        *ip = aud_sc.user_speed;
        return 0;

    case SNDCTL_DSP_STEREO:
        aud_sc.user_channels = (*ip != 0) ? 2 : 1;
        *ip = (aud_sc.user_channels == 2) ? 1 : 0;
        return 0;

    case SNDCTL_DSP_CHANNELS:
        if (*ip >= 2)
            aud_sc.user_channels = 2;
        else if (*ip == 1)
            aud_sc.user_channels = 1;
        *ip = aud_sc.user_channels;
        return 0;

    case SNDCTL_DSP_GETBLKSIZE:
        *ip = (int)AUD_FRAG_SIZE;
        return 0;

    case SNDCTL_DSP_SETFRAGMENT:
        return 0;

    case SNDCTL_DSP_GETCAPS:
        *ip = DSP_CAP_REALTIME | DSP_CAP_BATCH;
        return 0;

    case SNDCTL_DSP_NONBLOCK:
        aud_sc.nonblock = 1;
        return 0;

    case SNDCTL_DSP_GETOSPACE: {
        struct audio_buf_info *abi = (struct audio_buf_info *)data;
        u_int32_t space;
        s = splimp();
        aud_sync_rd();
        space = (AUD_RING_BYTES > AUD_RING_MARGIN + aud_sc.ring_used) ?
                (AUD_RING_BYTES - AUD_RING_MARGIN - aud_sc.ring_used) : 0u;
        splx(s);
        abi->fragsize   = (int)AUD_FRAG_SIZE;
        abi->fragstotal = (int)((AUD_RING_BYTES - AUD_RING_MARGIN) / AUD_FRAG_SIZE);
        abi->fragments  = (int)(space / AUD_FRAG_SIZE);
        abi->bytes      = (int)space;
        return 0;
    }

    case SNDCTL_DSP_GETODELAY: {
        u_int32_t played, rem_hw, fifo_words;
        s = splimp();
        played = aud_hw_played_frames();
        rem_hw = (aud_sc.written_hw_frames > played) ?
                 (aud_sc.written_hw_frames - played) : 0u;
        fifo_words = PANO_AUD_STATUS & 0x7FFu;
        if (fifo_words > rem_hw && rem_hw == 0u)
            fifo_words = 0u;
        splx(s);
        *ip = (int)((rem_hw / (u_int32_t)aud_sc.hw_rep) * aud_user_frame_bytes());
        return 0;
    }

    default:
        return ENOTTY;
    }
}

int
audselect(dev_t dev, int rw, struct proc *p)
{
    int min = minor(dev);
    int s, ready = 0;

    if (!aud_sc.attached || min != 0)
        return (rw == FWRITE);

    if (rw == FWRITE) {
        s = splimp();
        aud_sync_rd();
        if (!aud_sc.running ||
            (AUD_RING_BYTES > AUD_RING_MARGIN + AUD_FRAG_SIZE + aud_sc.ring_used))
            ready = 1;
        else
            selrecord(p, &aud_sc.wsel);
        splx(s);
    }
    return ready;
}
