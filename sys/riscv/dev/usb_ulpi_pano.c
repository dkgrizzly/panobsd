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
#include <sys/errno.h>

#include <machine/machConst.h>
#include <machine/hidio.h>
#include <machine/usb_ulpi.h>

#include "ulpi.h"

#define ULPI_PID_OUT        0x1u
#define ULPI_PID_ACK        0x2u
#define ULPI_PID_DATA0      0x3u
#define ULPI_PID_PING       0x4u
#define ULPI_PID_NYET       0x6u
#define ULPI_PID_IN         0x9u
#define ULPI_PID_NAK        0xAu
#define ULPI_PID_DATA1      0xBu
#define ULPI_PID_SETUP      0xDu
#define ULPI_PID_STALL      0xEu

#define ULPI_REG_FUNC_CTRL  0x04u
#define ULPI_REG_OTG_CTRL   0x0Au

#define USB_SPEED_FULL      0u
#define USB_SPEED_LOW       1u
#define USB_SPEED_HIGH      2u

#define USB_MAX_DEVS        8u
#define USB_MAX_HID_EPS     4u
#define HID_MAX_REPORTS     8u
#define HID_MAX_BUTTONS     5u
#define HID_RING_CAP        64u

extern void fbtty_input_char __P((int c));
extern void fb_pano_cursor_move __P((int16_t x, int16_t y));
extern void fb_pano_get_bounds __P((u_int16_t *w, u_int16_t *h));

struct hid_field {
    u_int8_t  present;
    u_int8_t  bit_size;
    u_int8_t  is_signed;
    u_int16_t bit_offset;
    int32_t   lmin;
    int32_t   lmax;
};

struct hid_report_fmt {
    u_int8_t  report_id;
    u_int8_t  kinds;       /* 1=kbd, 2=mouse */
    u_int16_t total_bits;
    u_int8_t  has_mod_bits;
    u_int16_t mod_bit_offset;
    u_int16_t key_array_bit_offset;
    u_int8_t  key_array_count;
    u_int8_t  nkro_present;
    u_int8_t  nkro_usage_min;
    u_int16_t nkro_bit_offset;
    u_int16_t nkro_bit_count;
    u_int8_t  button_count;
    u_int16_t button_bit_offset[HID_MAX_BUTTONS];
    struct hid_field rel_x;
    struct hid_field rel_y;
    struct hid_field abs_x;
    struct hid_field abs_y;
    struct hid_field wheel_v;
    struct hid_field wheel_h;
};

struct ulpi_hid_ep {
    u_int8_t  active;
    u_int8_t  iface;
    u_int8_t  proto;       /* 1=kbd, 2=mouse, 0=report-parsed */
    u_int8_t  ep_in;
    u_int8_t  dt_in;
    u_int8_t  mps_in;
    u_int8_t  has_report_ids;
    u_int8_t  report_count;
    u_int16_t rdesc_len;
    u_int8_t  last_keys[6];
    u_int8_t  last_mods;
    u_int8_t  last_nkro[32];
    struct hid_report_fmt reports[HID_MAX_REPORTS];
};

struct ulpi_usb_dev {
    u_int8_t  addr;
    u_int8_t  speed;
    u_int8_t  ep0_mps;
    u_int8_t  parent_addr;
    u_int8_t  parent_port;
    u_int8_t  tt_hub_addr;
    u_int8_t  tt_hub_port;
    u_int8_t  is_hub;
    u_int8_t  hub_ports;
    u_int8_t  hid_ep_count;
    u_int8_t  has_msc;
    u_int8_t  msc_iface;
    u_int8_t  msc_ep_in;
    u_int8_t  msc_ep_out;
    u_int16_t msc_mps_in;
    u_int16_t msc_mps_out;
    u_int16_t vid;
    u_int16_t pid;
    struct ulpi_hid_ep hid_eps[USB_MAX_HID_EPS];
};

static struct ulpi_usb_dev usb_devs[USB_MAX_DEVS];
static int ulpi_msc_slots[2] = { -1, -1 };
static volatile int ulpi_io_busy = 0;
static int ulpi_host_online = 0;
static int ulpi_root_hs = 0;
static int ulpi_poll_ticks = 0;
static u_int8_t ulpi_port_retries[USB_MAX_DEVS][8];
static void ulpi_hotplug_scan __P((void));

/* ukbd0 & ums0 ring buffers and state */
static struct ukbd_event ukbd_ring[HID_RING_CAP];
static u_int32_t ukbd_head = 0, ukbd_tail = 0;
static int ukbd_open_cnt = 0;
static int ukbd_mode = UKBD_MODE_TTY;
static int ukbd_caps_lock = 0;
static struct selinfo ukbd_sel;

static struct ums_event ums_ring[HID_RING_CAP];
static u_int32_t ums_head = 0, ums_tail = 0;
static int ums_open_cnt = 0;
static int ums_proto = UMS_PROTO_EVENT;
static int16_t ums_x = 320, ums_y = 240;
static u_int8_t ums_buttons = 0;
static struct selinfo ums_sel;

static void
ulpi_delay_us(u_int32_t us)
{
    u_int32_t t0 = PANO_TIME_US_LO;
    while ((u_int32_t)(PANO_TIME_US_LO - t0) < us)
        ;
}

static void
ulpi_delay_ms(u_int32_t ms)
{
    ulpi_delay_us(ms * 1000u);
}

static int
ulpi_wait_idle(u_int32_t timeout_us)
{
    u_int32_t t0 = PANO_TIME_US_LO;
    while (PANO_ULPI_STAT & PANO_ULPI_STAT_BUSY) {
        if ((u_int32_t)(PANO_TIME_US_LO - t0) > timeout_us)
            return -1;
    }
    return 0;
}

static int
ulpi_phy_write(u_int8_t addr, u_int8_t val)
{
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    PANO_ULPI_PHY_REG = (((u_int32_t)addr & 0x3Fu) << PANO_ULPI_PHY_ADDR_SHIFT) | val;
    return ulpi_wait_idle(3000u);
}

static int
ulpi_phy_read(u_int8_t addr)
{
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    PANO_ULPI_PHY_REG = PANO_ULPI_PHY_RD |
                        (((u_int32_t)addr & 0x3Fu) << PANO_ULPI_PHY_ADDR_SHIFT);
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    return (int)(PANO_ULPI_PHY_REG & 0xFFu);
}

static void
ulpi_wr_tx(const u_int8_t *src, u_int32_t len)
{
    u_int32_t i, words;
    if (len > 512u)
        len = 512u;
    words = (len + 3u) >> 2;
    for (i = 0; i < words; i++) {
        u_int32_t b0 = (i * 4u + 0u < len) ? src[i * 4u + 0u] : 0u;
        u_int32_t b1 = (i * 4u + 1u < len) ? src[i * 4u + 1u] : 0u;
        u_int32_t b2 = (i * 4u + 2u < len) ? src[i * 4u + 2u] : 0u;
        u_int32_t b3 = (i * 4u + 3u < len) ? src[i * 4u + 3u] : 0u;
        PANO_ULPI_TX_BUF_HS(i) = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }
}

static void
ulpi_rd_rx(u_int8_t *dst, u_int32_t len)
{
    u_int32_t i, words;
    if (len > 512u)
        len = 512u;
    words = (len + 3u) >> 2;
    for (i = 0; i < words; i++) {
        u_int32_t w = PANO_ULPI_RX_BUF_HS(i);
        if (i * 4u + 0u < len) dst[i * 4u + 0u] = (u_int8_t)(w & 0xFFu);
        if (i * 4u + 1u < len) dst[i * 4u + 1u] = (u_int8_t)((w >> 8) & 0xFFu);
        if (i * 4u + 2u < len) dst[i * 4u + 2u] = (u_int8_t)((w >> 16) & 0xFFu);
        if (i * 4u + 3u < len) dst[i * 4u + 3u] = (u_int8_t)((w >> 24) & 0xFFu);
    }
}

static u_int32_t
ulpi_xfer_cmd(u_int16_t len, u_int8_t ep, u_int8_t addr, u_int8_t pid,
    u_int8_t dt, int has_data, int send_ack, int use_split)
{
    return ((u_int32_t)(len & PANO_ULPI_XFER_LEN_MASK)) |
           (((u_int32_t)((len >> 7) & 0x7u)) << PANO_ULPI_XFER_LEN_HI_SHIFT) |
           (((u_int32_t)ep & 0xFu) << PANO_ULPI_XFER_EP_SHIFT) |
           (((u_int32_t)addr & 0x7Fu) << PANO_ULPI_XFER_ADDR_SHIFT) |
           (((u_int32_t)pid & 0xFu) << PANO_ULPI_XFER_PID_SHIFT) |
           (dt ? PANO_ULPI_XFER_DATA1 : 0u) |
           (has_data ? PANO_ULPI_XFER_HAS_DATA : 0u) |
           (send_ack ? PANO_ULPI_XFER_SEND_ACK : 0u) |
           (use_split ? PANO_ULPI_XFER_USE_SPLIT : 0u);
}

static int
ulpi_ping_wait(const struct ulpi_usb_dev *dev, u_int8_t ep, u_int32_t timeout_us)
{
    u_int32_t t0 = PANO_TIME_US_LO;
    u_int32_t pings = 0u, errs = 0u;

    for (;;) {
        u_int32_t st;
        u_int8_t rx_pid;

        if (ulpi_wait_idle(5000u) != 0)
            return -1;
        PANO_ULPI_XFER = ulpi_xfer_cmd(0u, ep, dev ? dev->addr : 0u,
            ULPI_PID_PING, 0u, 0, 0, 0);
        if (ulpi_wait_idle(10000u) != 0)
            return -1;

        st = PANO_ULPI_STAT;
        if ((st & PANO_ULPI_STAT_RX_OK) == 0u ||
            (st & (PANO_ULPI_STAT_RX_TMO | PANO_ULPI_STAT_RX_CRC_ERR)) != 0u) {
            if (++errs >= 24u)
                return -1;
            ulpi_delay_us(50u);
            continue;
        }
        rx_pid = (u_int8_t)((st >> PANO_ULPI_STAT_RX_PID_SHIFT) & 0xFu);
        if (rx_pid == ULPI_PID_ACK)
            return 0;
        if (rx_pid == ULPI_PID_STALL)
            return -2;
        if ((u_int32_t)(PANO_TIME_US_LO - t0) >= timeout_us)
            return -1;
        pings++;
        ulpi_delay_us((pings <= 16u) ? 20u : 100u);
    }
}

static int
ulpi_split_pkt_xfer(const struct ulpi_usb_dev *dev, u_int8_t ep, u_int8_t pid,
    u_int8_t *dt_io, void *buf, u_int16_t len, u_int32_t nak_timeout_us, u_int8_t et)
{
    u_int8_t dt = dt_io ? (*dt_io & 1u) : 0u;
    int has_data = (pid == ULPI_PID_SETUP || pid == ULPI_PID_OUT) ? 1 : 0;
    u_int32_t t0 = PANO_TIME_US_LO;
    u_int32_t split_ss, split_cs;
    u_int32_t errs = 0u, naks = 0u;

    split_ss = ((u_int32_t)dev->tt_hub_addr & PANO_ULPI_SPLIT_HUB_MASK) |
               (((u_int32_t)dev->tt_hub_port & 0x7Fu) << PANO_ULPI_SPLIT_PORT_SHIFT) |
               ((dev->speed == USB_SPEED_LOW) ? PANO_ULPI_SPLIT_LS : 0u) |
               (((u_int32_t)et & 3u) << PANO_ULPI_SPLIT_ET_SHIFT);
    split_cs = ((u_int32_t)dev->tt_hub_addr & PANO_ULPI_SPLIT_HUB_MASK) |
               PANO_ULPI_SPLIT_CSPLIT |
               (((u_int32_t)dev->tt_hub_port & 0x7Fu) << PANO_ULPI_SPLIT_PORT_SHIFT) |
               (((u_int32_t)et & 3u) << PANO_ULPI_SPLIT_ET_SHIFT);

    PANO_ULPI_CTRL &= ~PANO_ULPI_CTRL_LS_PRE;
    if (has_data && len > 0u)
        ulpi_wr_tx((const u_int8_t *)buf, len);

    for (;;) {
        u_int32_t st;
        u_int8_t rx_pid;
        int cs_tries, restart_ss = 0;

        /* Stage 1: Start-Split (SSPLIT) */
        for (;;) {
            if (ulpi_wait_idle(5000u) != 0)
                return -1;
            PANO_ULPI_SPLIT = split_ss;
            PANO_ULPI_XFER = ulpi_xfer_cmd(has_data ? len : 0u, ep, dev->addr,
                pid, dt, has_data, 0, 1);
            if (ulpi_wait_idle(10000u) != 0)
                return -1;
            st = PANO_ULPI_STAT;
            if ((st & PANO_ULPI_STAT_RX_OK) == 0u ||
                (st & (PANO_ULPI_STAT_RX_TMO | PANO_ULPI_STAT_RX_CRC_ERR)) != 0u) {
                if (nak_timeout_us == 0u)
                    return 0;
                if (++errs >= 24u)
                    return -1;
                ulpi_delay_us(100u);
                continue;
            }
            rx_pid = (u_int8_t)((st >> PANO_ULPI_STAT_RX_PID_SHIFT) & 0xFu);
            if (rx_pid == ULPI_PID_STALL)
                return -2;
            if (rx_pid == ULPI_PID_ACK)
                break;
            if (nak_timeout_us == 0u)
                return 0;
            if ((u_int32_t)(PANO_TIME_US_LO - t0) >= nak_timeout_us)
                return -1;
            ulpi_delay_us(50u);
        }

        /* Stage 2: Complete-Split (CSPLIT) */
        for (cs_tries = 0; cs_tries < 64; cs_tries++) {
            ulpi_delay_us((et == 3u) ? 40u : 25u);
            if (ulpi_wait_idle(5000u) != 0)
                return -1;
            PANO_ULPI_SPLIT = split_cs;
            PANO_ULPI_XFER = ulpi_xfer_cmd(0u, ep, dev->addr, pid, 0u, 0, 0, 1);
            if (ulpi_wait_idle(10000u) != 0)
                return -1;
            st = PANO_ULPI_STAT;
            if ((st & PANO_ULPI_STAT_RX_OK) == 0u ||
                (st & (PANO_ULPI_STAT_RX_TMO | PANO_ULPI_STAT_RX_CRC_ERR)) != 0u) {
                if (nak_timeout_us == 0u)
                    return 0;
                if (++errs >= 24u)
                    return -1;
                restart_ss = 1;
                break;
            }
            rx_pid = (u_int8_t)((st >> PANO_ULPI_STAT_RX_PID_SHIFT) & 0xFu);
            if (rx_pid == ULPI_PID_STALL)
                return -2;
            if (rx_pid == ULPI_PID_NYET)
                continue;
            if (rx_pid == ULPI_PID_NAK) {
                if (nak_timeout_us == 0u)
                    return 0;
                if ((u_int32_t)(PANO_TIME_US_LO - t0) >= nak_timeout_us)
                    return -1;
                naks++;
                ulpi_delay_us((naks <= 16u) ? 50u : 200u);
                restart_ss = 1;
                break;
            }
            if (has_data) {
                if (rx_pid != ULPI_PID_ACK) {
                    if (nak_timeout_us == 0u) return 0;
                    restart_ss = 1;
                    break;
                }
                if (dt_io) *dt_io = (u_int8_t)(dt ^ 1u);
                return (int)len;
            } else {
                u_int16_t rx_len;
                if (rx_pid != ULPI_PID_DATA0 && rx_pid != ULPI_PID_DATA1) {
                    if (nak_timeout_us == 0u) return 0;
                    restart_ss = 1;
                    break;
                }
                if (dt_io) {
                    u_int8_t exp_pid = dt ? ULPI_PID_DATA1 : ULPI_PID_DATA0;
                    if (rx_pid != exp_pid) {
                        if (nak_timeout_us == 0u) return 0;
                        if (++errs >= 24u) return -1;
                        restart_ss = 1;
                        break;
                    }
                }
                rx_len = (u_int16_t)(PANO_ULPI_STAT2 & PANO_ULPI_STAT2_RX_LEN_MASK);
                if (rx_len > len) rx_len = len;
                if (rx_len > 0u && buf)
                    ulpi_rd_rx((u_int8_t *)buf, rx_len);
                if (dt_io) *dt_io = (u_int8_t)(dt ^ 1u);
                return (int)rx_len;
            }
        }
        if (!restart_ss) {
            if (nak_timeout_us == 0u)
                return 0;
            if ((u_int32_t)(PANO_TIME_US_LO - t0) >= nak_timeout_us)
                return -1;
        }
    }
}

static int
ulpi_pkt_xfer_ex(const struct ulpi_usb_dev *dev, u_int8_t ep, u_int8_t pid,
    u_int8_t *dt_io, void *buf, u_int16_t len, u_int32_t nak_timeout_us,
    int *need_ping)
{
    u_int8_t dt = dt_io ? (*dt_io & 1u) : 0u;
    int has_data = (pid == ULPI_PID_SETUP || pid == ULPI_PID_OUT) ? 1 : 0;
    u_int32_t t0 = PANO_TIME_US_LO;
    u_int32_t naks = 0u, bus_errs = 0u, ctrl;

    if (ulpi_root_hs && dev && dev->speed != USB_SPEED_HIGH && dev->tt_hub_addr != 0u) {
        u_int8_t et = (ep == 0u) ? 0u : ((nak_timeout_us == 0u) ? 3u : 2u);
        return ulpi_split_pkt_xfer(dev, ep, pid, dt_io, buf, len, nak_timeout_us, et);
    }

    if (dev && dev->speed == USB_SPEED_HIGH && pid == ULPI_PID_OUT &&
        need_ping && *need_ping) {
        int prc = ulpi_ping_wait(dev, ep, nak_timeout_us);
        if (prc < 0)
            return prc;
        *need_ping = 0;
    }

    ctrl = PANO_ULPI_CTRL;
    if (!ulpi_root_hs && dev && dev->speed == USB_SPEED_LOW)
        ctrl |= PANO_ULPI_CTRL_LS_PRE;
    else
        ctrl &= ~PANO_ULPI_CTRL_LS_PRE;
    PANO_ULPI_CTRL = ctrl;

    if (has_data && len > 0u)
        ulpi_wr_tx((const u_int8_t *)buf, len);

    for (;;) {
        u_int32_t st;
        u_int8_t rx_pid;

        if (ulpi_wait_idle(5000u) != 0)
            return -1;
        PANO_ULPI_XFER = ulpi_xfer_cmd(len, ep, dev ? dev->addr : 0u, pid, dt,
            has_data, (pid == ULPI_PID_IN) ? 1 : 0, 0);
        if (ulpi_wait_idle(10000u) != 0)
            return -1;

        st = PANO_ULPI_STAT;
        if ((st & PANO_ULPI_STAT_RX_OK) == 0u ||
            (st & (PANO_ULPI_STAT_RX_TMO | PANO_ULPI_STAT_RX_CRC_ERR)) != 0u) {
            if (nak_timeout_us == 0u)
                return 0;
            if (++bus_errs >= 24u)
                return -1;
            ulpi_delay_us(150u);
            continue;
        }

        rx_pid = (u_int8_t)((st >> PANO_ULPI_STAT_RX_PID_SHIFT) & 0xFu);
        if (rx_pid == ULPI_PID_STALL)
            return -2;
        if (has_data && pid == ULPI_PID_OUT && rx_pid == ULPI_PID_NYET &&
            dev && dev->speed == USB_SPEED_HIGH) {
            /* HS NYET acknowledges receipt of this OUT DATA while asking for PING next time */
            if (dt_io) *dt_io = (u_int8_t)(dt ^ 1u);
            if (need_ping) {
                *need_ping = 1;
            } else {
                int prc = ulpi_ping_wait(dev, ep, nak_timeout_us);
                if (prc < 0)
                    return prc;
            }
            return (int)len;
        }
        if (rx_pid == ULPI_PID_NAK) {
            u_int32_t dly;
            if (nak_timeout_us == 0u)
                return 0;
            bus_errs = 0u;
            if ((u_int32_t)(PANO_TIME_US_LO - t0) >= nak_timeout_us)
                return -1;
            if (has_data && pid == ULPI_PID_OUT && dev && dev->speed == USB_SPEED_HIGH) {
                int prc = ulpi_ping_wait(dev, ep,
                    nak_timeout_us - (u_int32_t)(PANO_TIME_US_LO - t0));
                if (prc < 0)
                    return prc;
                continue;
            }
            naks++;
            dly = (naks <= 16u) ? 50u : ((naks <= 80u) ? 200u : 1000u);
            ulpi_delay_us(dly);
            continue;
        }
        if (has_data) {
            if (rx_pid != ULPI_PID_ACK) {
                if (nak_timeout_us == 0u) return 0;
                if (++bus_errs >= 24u) return -1;
                ulpi_delay_us(150u);
                continue;
            }
            if (dt_io) *dt_io = (u_int8_t)(dt ^ 1u);
            return (int)len;
        } else {
            u_int16_t rx_len;
            if (rx_pid != ULPI_PID_DATA0 && rx_pid != ULPI_PID_DATA1) {
                if (nak_timeout_us == 0u) return 0;
                if (++bus_errs >= 24u) return -1;
                ulpi_delay_us(150u);
                continue;
            }
            if (dt_io) {
                u_int8_t exp_pid = dt ? ULPI_PID_DATA1 : ULPI_PID_DATA0;
                if (rx_pid != exp_pid) {
                    if (nak_timeout_us == 0u) return 0;
                    if (++bus_errs >= 24u) return -1;
                    ulpi_delay_us(150u);
                    continue;
                }
            }
            rx_len = (u_int16_t)(PANO_ULPI_STAT2 & PANO_ULPI_STAT2_RX_LEN_MASK);
            if (rx_len > len) rx_len = len;
            if (rx_len > 0u && buf)
                ulpi_rd_rx((u_int8_t *)buf, rx_len);
            if (dt_io) *dt_io = (u_int8_t)(dt ^ 1u);
            return (int)rx_len;
        }
    }
}

static int
ulpi_pkt_xfer(const struct ulpi_usb_dev *dev, u_int8_t ep, u_int8_t pid,
    u_int8_t *dt_io, void *buf, u_int16_t len, u_int32_t nak_timeout_us)
{
    return ulpi_pkt_xfer_ex(dev, ep, pid, dt_io, buf, len, nak_timeout_us, NULL);
}

static int
ulpi_ctrl_xfer(const struct ulpi_usb_dev *dev, u_int8_t bmRequestType,
    u_int8_t bRequest, u_int16_t wValue, u_int16_t wIndex,
    void *data, u_int16_t wLength)
{
    u_int8_t setup[8];
    u_int8_t dt = 0;
    u_int16_t mps;
    u_int32_t done = 0;
    int rc, dir_in;

    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (u_int8_t)(wValue & 0xFFu);
    setup[3] = (u_int8_t)(wValue >> 8);
    setup[4] = (u_int8_t)(wIndex & 0xFFu);
    setup[5] = (u_int8_t)(wIndex >> 8);
    setup[6] = (u_int8_t)(wLength & 0xFFu);
    setup[7] = (u_int8_t)(wLength >> 8);

    rc = ulpi_pkt_xfer(dev, 0, ULPI_PID_SETUP, &dt, setup, 8, 500000u);
    if (rc < 0)
        return rc;

    mps = (dev && dev->ep0_mps >= 8u && dev->ep0_mps <= 64u) ? dev->ep0_mps : 64u;
    dir_in = (bmRequestType & 0x80u) ? 1 : 0;
    dt = 1;
    while (done < wLength) {
        u_int16_t chunk = (wLength - done > mps) ? mps : (u_int16_t)(wLength - done);
        rc = ulpi_pkt_xfer(dev, 0, dir_in ? ULPI_PID_IN : ULPI_PID_OUT,
            &dt, (u_int8_t *)data + done, chunk, 500000u);
        if (rc < 0)
            return rc;
        done += (u_int32_t)rc;
        if ((u_int16_t)rc < chunk)
            break;
    }

    dt = 1;
    rc = ulpi_pkt_xfer(dev, 0, dir_in ? ULPI_PID_OUT : ULPI_PID_IN, &dt, NULL, 0, 500000u);
    if (rc < 0)
        return rc;
    return dir_in ? (int)done : (int)wLength;
}

/* -------------------------------------------------------------------------
 * US QWERTY HID keymap & ukbd0 / ums0 ring buffer producers
 * ------------------------------------------------------------------------- */
static int
hid_usage_to_ascii(u_int8_t usage, u_int8_t mods)
{
    static const char lower_alpha[] = "abcdefghijklmnopqrstuvwxyz";
    static const char upper_alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const char norm_digits[] = "1234567890";
    static const char shift_digits[] = "!@#$%^&*()";
    static const char norm_punct[] = "\r\x1b\x7f\t -=[]\\`;'`,./";
    static const char shift_punct[] = "\r\x1b\x7f\t _+{}|~:\"~<>?";
    int shift = ((mods & 0x22u) != 0);
    int ctrl  = ((mods & 0x11u) != 0);

    if (usage >= 0x04u && usage <= 0x1Du) {
        int idx = usage - 0x04u;
        int upper = shift ^ ukbd_caps_lock;
        char c = upper ? upper_alpha[idx] : lower_alpha[idx];
        if (ctrl)
            return (idx + 1);
        return (int)(u_int8_t)c;
    }
    if (usage >= 0x1Eu && usage <= 0x27u)
        return (int)(u_int8_t)(shift ? shift_digits[usage - 0x1Eu] : norm_digits[usage - 0x1Eu]);
    if (usage >= 0x28u && usage <= 0x38u)
        return (int)(u_int8_t)(shift ? shift_punct[usage - 0x28u] : norm_punct[usage - 0x28u]);
    return 0;
}

static void
ukbd_enqueue_raw(const struct ukbd_event *ev)
{
    u_int32_t next = (ukbd_head + 1u) % HID_RING_CAP;
    if (next == ukbd_tail)
        ukbd_tail = (ukbd_tail + 1u) % HID_RING_CAP;
    ukbd_ring[ukbd_head] = *ev;
    ukbd_head = next;
    wakeup((caddr_t)&ukbd_ring);
    selwakeup(&ukbd_sel);
}

static void
ukbd_dispatch_key(u_int8_t usage, u_int8_t mods, int pressed)
{
    struct ukbd_event ev;
    int ascii = 0;

    if (pressed && usage == 0x39u) {
        ukbd_caps_lock ^= 1;
        return;
    }
    if (pressed)
        ascii = hid_usage_to_ascii(usage, mods);

    ev.usage     = usage;
    ev.modifiers = mods;
    ev.pressed   = pressed ? 1 : 0;
    ev.ascii     = (u_int8_t)(ascii & 0xFF);

    if (ukbd_open_cnt > 0 || ukbd_mode == UKBD_MODE_RAW)
        ukbd_enqueue_raw(&ev);

    if (pressed && ukbd_mode == UKBD_MODE_TTY) {
        if (ascii > 0) {
            fbtty_input_char(ascii);
        } else {
            const char *seq = NULL;
            switch (usage) {
            case 0x4Cu: seq = "\x1b[3~"; break; /* Delete */
            case 0x4Fu: seq = "\x1b[C"; break;  /* Right */
            case 0x50u: seq = "\x1b[D"; break;  /* Left */
            case 0x51u: seq = "\x1b[B"; break;  /* Down */
            case 0x52u: seq = "\x1b[A"; break;  /* Up */
            case 0x4Au: seq = "\x1b[H"; break;  /* Home */
            case 0x4Du: seq = "\x1b[F"; break;  /* End */
            default: break;
            }
            while (seq && *seq)
                fbtty_input_char(*seq++);
        }
    }
}

static void
ums_enqueue_event(const struct ums_event *ev)
{
    u_int16_t max_w = 640, max_h = 480;
    int32_t nx, ny;
    u_int32_t next;

    fb_pano_get_bounds(&max_w, &max_h);
    if (ev->flags & UMS_FLAG_ABS) {
        nx = (int32_t)ev->dx;
        ny = (int32_t)ev->dy;
    } else {
        nx = (int32_t)ums_x + (int32_t)ev->dx;
        ny = (int32_t)ums_y + (int32_t)ev->dy;
    }
    if (nx < 0) nx = 0;
    if (ny < 0) ny = 0;
    if (nx >= (int32_t)max_w) nx = (int32_t)max_w - 1;
    if (ny >= (int32_t)max_h) ny = (int32_t)max_h - 1;
    ums_x = (int16_t)nx;
    ums_y = (int16_t)ny;
    ums_buttons = ev->buttons;
    fb_pano_cursor_move(ums_x, ums_y);

    if (ums_head != ums_tail) {
        u_int32_t last = (ums_head + HID_RING_CAP - 1u) % HID_RING_CAP;
        struct ums_event *prev = &ums_ring[last];
        if (prev->buttons == ev->buttons && prev->dz == 0 && ev->dz == 0 &&
            (prev->flags & UMS_FLAG_ABS) == (ev->flags & UMS_FLAG_ABS)) {
            if (ev->flags & UMS_FLAG_ABS) {
                prev->dx = ev->dx;
                prev->dy = ev->dy;
            } else {
                int32_t sdx = (int32_t)prev->dx + (int32_t)ev->dx;
                int32_t sdy = (int32_t)prev->dy + (int32_t)ev->dy;
                if (sdx > 32767) sdx = 32767;
                if (sdx < -32767) sdx = -32767;
                if (sdy > 32767) sdy = 32767;
                if (sdy < -32767) sdy = -32767;
                prev->dx = (int16_t)sdx;
                prev->dy = (int16_t)sdy;
            }
            wakeup((caddr_t)&ums_ring);
            selwakeup(&ums_sel);
            return;
        }
    }

    next = (ums_head + 1u) % HID_RING_CAP;
    if (next == ums_tail)
        ums_tail = (ums_tail + 1u) % HID_RING_CAP;
    ums_ring[ums_head] = *ev;
    ums_head = next;
    wakeup((caddr_t)&ums_ring);
    selwakeup(&ums_sel);
}

/* -------------------------------------------------------------------------
 * Minimal HID Report Descriptor Parser & Report Decoder
 * ------------------------------------------------------------------------- */
static u_int32_t
extract_bits_u(const u_int8_t *buf, u_int32_t len, u_int16_t off, u_int8_t sz)
{
    u_int32_t v = 0, i;
    for (i = 0; i < sz; i++) {
        u_int32_t bit = off + i;
        u_int32_t byte_idx = bit >> 3;
        if (byte_idx < len && ((buf[byte_idx] >> (bit & 7u)) & 1u))
            v |= (1u << i);
    }
    return v;
}

static int32_t
extract_bits_s(const u_int8_t *buf, u_int32_t len, const struct hid_field *f)
{
    u_int32_t v = extract_bits_u(buf, len, f->bit_offset, f->bit_size);
    if (f->is_signed && f->bit_size > 0 && f->bit_size < 32 &&
        (v & (1u << (f->bit_size - 1u))))
        v |= ~((1u << f->bit_size) - 1u);
    return (int32_t)v;
}

static struct hid_report_fmt *
find_report_slot(struct ulpi_hid_ep *hep, u_int8_t rep_id)
{
    u_int8_t i;
    for (i = 0; i < hep->report_count; i++) {
        if (hep->reports[i].report_id == rep_id)
            return &hep->reports[i];
    }
    if (hep->report_count >= HID_MAX_REPORTS)
        return NULL;
    i = hep->report_count++;
    bzero(&hep->reports[i], sizeof(hep->reports[i]));
    hep->reports[i].report_id = rep_id;
    return &hep->reports[i];
}

static void
parse_hid_report_desc(struct ulpi_hid_ep *hep, const u_int8_t *desc, u_int16_t dlen)
{
    struct {
        u_int32_t page;
        int32_t   lmin;
        int32_t   lmax;
        u_int32_t rsize;
        u_int32_t rcount;
        u_int8_t  rid;
    } g, gstack[4];
    u_int32_t usages[32], umin = 0, umax = 0;
    u_int16_t ucnt = 0;
    int has_range = 0, gsp = 0;
    u_int16_t pos = 0;

    bzero(&g, sizeof(g));
    g.lmax = 32767;
    hep->report_count = 0;
    hep->has_report_ids = 0;

    while (pos < dlen) {
        u_int8_t b = desc[pos++];
        u_int8_t sz, type, tag;
        u_int32_t val = 0, i;
        int32_t sval = 0;

        if (b == 0xFEu) {
            if (pos + 2 <= dlen) pos += (u_int16_t)(2 + desc[pos]);
            continue;
        }
        sz = (b & 3u) == 3u ? 4u : (b & 3u);
        type = (b >> 2) & 3u;
        tag  = (b >> 4) & 0xFu;
        if (pos + sz > dlen)
            break;
        for (i = 0; i < sz; i++)
            val |= ((u_int32_t)desc[pos + i]) << (8u * i);
        pos += sz;
        sval = (int32_t)val;
        if (sz == 1 && (val & 0x80u)) sval |= (int32_t)0xFFFFFF00u;
        else if (sz == 2 && (val & 0x8000u)) sval |= (int32_t)0xFFFF0000u;

        if (type == 1u) {
            switch (tag) {
            case 0x0u: g.page   = val; break;
            case 0x1u: g.lmin   = sval; break;
            case 0x2u: g.lmax   = (g.lmin >= 0 && sval < 0 && sz <= 2) ? (int32_t)val : sval; break;
            case 0x7u: g.rsize  = val; break;
            case 0x8u: g.rid    = (u_int8_t)val; break;
            case 0x9u: g.rcount = val; break;
            case 0xAu: if (gsp < 4) gstack[gsp++] = g; break;
            case 0xBu: if (gsp > 0) g = gstack[--gsp]; break;
            default: break;
            }
        } else if (type == 2u) {
            if (tag == 0x0u && ucnt < 32u)
                usages[ucnt++] = (sz <= 2 && (val >> 16) == 0) ? ((g.page << 16) | val) : val;
            else if (tag == 0x1u) { umin = val; has_range = 1; }
            else if (tag == 0x2u) { umax = val; has_range = 1; }
        } else if (type == 0u) {
            if (tag == 0x8u && g.rsize > 0 && g.rsize <= 32 && g.rcount > 0 && g.rcount <= 256) {
                struct hid_report_fmt *rep = find_report_slot(hep, g.rid);
                if (rep) {
                    u_int16_t base;
                    if (g.rid != 0u) {
                        hep->has_report_ids = 1;
                        if (rep->total_bits < 8) rep->total_bits = 8;
                    }
                    base = rep->total_bits;
                    rep->total_bits += (u_int16_t)(g.rsize * g.rcount);
                    if (!(val & 1u)) {
                        int is_var = (val & 2u) != 0;
                        int is_rel = (val & 4u) != 0;
                        u_int16_t gp = (u_int16_t)(g.page & 0xFFFFu);
                        if (!is_var && gp == 0x07u && g.rsize == 8u && rep->key_array_count == 0) {
                            rep->key_array_bit_offset = base;
                            rep->key_array_count = (u_int8_t)(g.rcount > 6u ? 6u : g.rcount);
                            rep->kinds |= 1u;
                        } else if (is_var) {
                            for (i = 0; i < g.rcount; i++) {
                                u_int32_t fu = has_range
                                    ? (((umin >> 16) ? umin : ((g.page << 16) | umin)) + i)
                                    : (ucnt ? usages[i < ucnt ? i : ucnt - 1u] : (g.page << 16));
                                u_int16_t page = (u_int16_t)(fu >> 16);
                                u_int16_t u    = (u_int16_t)(fu & 0xFFFFu);
                                u_int16_t off  = (u_int16_t)(base + i * g.rsize);
                                if (has_range && u > (((umin >> 16) ? umax : umax) & 0xFFFFu))
                                    u = (u_int16_t)(umax & 0xFFFFu);
                                if (page == 0x07u && g.rsize == 1u) {
                                    if (u == 0xE0u && !rep->has_mod_bits && i + 8 <= g.rcount) {
                                        rep->has_mod_bits = 1;
                                        rep->mod_bit_offset = off;
                                        rep->kinds |= 1u;
                                    } else if (i == 0 && u <= 0x04u && g.rcount >= 64u && !rep->nkro_present) {
                                        rep->nkro_present = 1;
                                        rep->nkro_usage_min = (u_int8_t)u;
                                        rep->nkro_bit_offset = off;
                                        rep->nkro_bit_count = (u_int16_t)(g.rcount > 256u ? 256u : g.rcount);
                                        rep->kinds |= 1u;
                                    }
                                } else if (page == 0x09u && g.rsize == 1u && u >= 1u && u <= HID_MAX_BUTTONS) {
                                    u_int8_t bi = (u_int8_t)(u - 1u);
                                    if (rep->button_count <= bi) rep->button_count = bi + 1u;
                                    rep->button_bit_offset[bi] = off;
                                    rep->kinds |= 2u;
                                } else if (page == 0x0Du && g.rsize == 1u && u == 0x42u) {
                                    if (rep->button_count < 1u) rep->button_count = 1u;
                                    rep->button_bit_offset[0] = off;
                                    rep->kinds |= 2u;
                                } else if (page == 0x01u && is_rel) {
                                    struct hid_field *fld = (u == 0x30u) ? &rep->rel_x :
                                                            (u == 0x31u) ? &rep->rel_y :
                                                            (u == 0x38u) ? &rep->wheel_v : NULL;
                                    if (fld) {
                                        fld->present = 1;
                                        fld->bit_offset = off;
                                        fld->bit_size = (u_int8_t)g.rsize;
                                        fld->is_signed = (g.lmin < 0) ? 1 : 0;
                                        rep->kinds |= 2u;
                                    }
                                } else if (page == 0x01u && !is_rel && (u == 0x30u || u == 0x31u)) {
                                    struct hid_field *fld = (u == 0x30u) ? &rep->abs_x : &rep->abs_y;
                                    fld->present = 1;
                                    fld->bit_offset = off;
                                    fld->bit_size = (u_int8_t)g.rsize;
                                    fld->is_signed = (g.lmin < 0) ? 1 : 0;
                                    fld->lmin = g.lmin;
                                    fld->lmax = g.lmax;
                                    rep->kinds |= 2u;
                                } else if (page == 0x0Cu && u == 0x0238u && is_rel) {
                                    rep->wheel_h.present = 1;
                                    rep->wheel_h.bit_offset = off;
                                    rep->wheel_h.bit_size = (u_int8_t)g.rsize;
                                    rep->wheel_h.is_signed = (g.lmin < 0) ? 1 : 0;
                                    rep->kinds |= 2u;
                                }
                            }
                        }
                    }
                }
            }
            ucnt = 0;
            has_range = 0;
        }
    }
}

static int16_t
hid_scale_abs(int32_t raw, const struct hid_field *f, u_int16_t max_px)
{
    int32_t lmin = f->lmin;
    int32_t lmax = f->lmax;
    int32_t span;
    u_int32_t num, den;

    if (max_px <= 1u)
        return 0;
    if (lmax <= lmin) {
        lmin = 0;
        lmax = 32767;
    }
    if (raw < lmin) raw = lmin;
    if (raw > lmax) raw = lmax;
    span = lmax - lmin;
    if (span <= 0)
        return 0;
    num = (u_int32_t)(raw - lmin);
    den = (u_int32_t)span;
    if (den > 65535u) {
        num >>= 8;
        den >>= 8;
        if (den == 0u) den = 1u;
    }
    return (int16_t)((num * (u_int32_t)(max_px - 1u) + (den >> 1)) / den);
}

static void
decode_hid_packet(struct ulpi_hid_ep *hep, const u_int8_t *buf, u_int32_t len)
{
    struct hid_report_fmt *rep = NULL;
    u_int8_t i;

    if (len == 0u)
        return;

    if (hep->report_count > 0u) {
        u_int8_t rid = hep->has_report_ids ? buf[0] : 0u;
        for (i = 0; i < hep->report_count; i++) {
            if (hep->reports[i].report_id == rid) {
                rep = &hep->reports[i];
                break;
            }
        }
    }

    if (!rep) {
        /* Boot protocol fallback */
        if (hep->proto == 1u && len >= 3u) {
            u_int8_t mods = buf[0];
            for (i = 2u; i < 8u && i < len; i++) {
                u_int8_t k = buf[i];
                int seen = 0, j;
                if (k < 4u) continue;
                for (j = 0; j < 6; j++)
                    if (hep->last_keys[j] == k) seen = 1;
                if (!seen)
                    ukbd_dispatch_key(k, mods, 1);
            }
            for (i = 0; i < 6u; i++) {
                u_int8_t oldk = hep->last_keys[i];
                u_int8_t nextk = (i + 2u < len) ? buf[i + 2u] : 0u;
                if (oldk >= 4u) {
                    int still = 0;
                    u_int32_t j;
                    for (j = 2u; j < 8u && j < len; j++)
                        if (buf[j] == oldk) still = 1;
                    if (!still)
                        ukbd_dispatch_key(oldk, mods, 0);
                }
                hep->last_keys[i] = nextk;
            }
            hep->last_mods = mods;
        } else if (hep->proto == 2u && len >= 3u) {
            struct ums_event ev;
            ev.buttons = buf[0] & 0x1Fu;
            ev.dx      = (int8_t)buf[1];
            ev.dy      = (int8_t)buf[2];
            ev.dz      = (len >= 4u) ? (int8_t)buf[3] : 0;
            ev.dw      = 0;
            ev.flags   = 0;
            ums_enqueue_event(&ev);
        }
        return;
    }

    if (rep->kinds & 1u) {
        u_int8_t mods = rep->has_mod_bits
            ? (u_int8_t)extract_bits_u(buf, len, rep->mod_bit_offset, 8) : 0u;
        u_int8_t cur_keys[6];
        bzero(cur_keys, sizeof(cur_keys));
        for (i = 0; i < rep->key_array_count && i < 6u; i++)
            cur_keys[i] = (u_int8_t)extract_bits_u(buf, len,
                (u_int16_t)(rep->key_array_bit_offset + i * 8u), 8);
        for (i = 0; i < rep->key_array_count && i < 6u; i++) {
            u_int8_t k = cur_keys[i], j;
            int seen = 0;
            if (k < 4u) continue;
            for (j = 0; j < 6u; j++)
                if (hep->last_keys[j] == k) seen = 1;
            if (!seen) ukbd_dispatch_key(k, mods, 1);
        }
        for (i = 0; i < 6u; i++) {
            u_int8_t oldk = hep->last_keys[i], j;
            if (oldk >= 4u) {
                int still = 0;
                for (j = 0; j < 6u; j++)
                    if (cur_keys[j] == oldk) still = 1;
                if (!still) ukbd_dispatch_key(oldk, mods, 0);
            }
            hep->last_keys[i] = cur_keys[i];
        }
        if (rep->nkro_present) {
            u_int16_t b;
            for (b = 0; b < rep->nkro_bit_count && b < 256u; b++) {
                u_int8_t bit = (u_int8_t)extract_bits_u(buf, len,
                    (u_int16_t)(rep->nkro_bit_offset + b), 1);
                u_int8_t prev = (hep->last_nkro[b >> 3] >> (b & 7u)) & 1u;
                if (bit && !prev)
                    ukbd_dispatch_key((u_int8_t)(rep->nkro_usage_min + b), mods, 1);
                else if (!bit && prev)
                    ukbd_dispatch_key((u_int8_t)(rep->nkro_usage_min + b), mods, 0);
                if (bit) hep->last_nkro[b >> 3] |= (u_int8_t)(1u << (b & 7u));
                else     hep->last_nkro[b >> 3] &= (u_int8_t)~(1u << (b & 7u));
            }
        }
        hep->last_mods = mods;
    }

    if (rep->kinds & 2u) {
        struct ums_event ev;
        bzero(&ev, sizeof(ev));
        for (i = 0; i < rep->button_count && i < HID_MAX_BUTTONS; i++) {
            if (extract_bits_u(buf, len, rep->button_bit_offset[i], 1))
                ev.buttons |= (u_int8_t)(1u << i);
        }
        if (rep->abs_x.present || rep->abs_y.present) {
            u_int16_t fb_w = 640, fb_h = 480;
            fb_pano_get_bounds(&fb_w, &fb_h);
            ev.flags = UMS_FLAG_ABS;
            if (rep->abs_x.present) {
                int32_t raw_x = rep->abs_x.is_signed
                    ? extract_bits_s(buf, len, &rep->abs_x)
                    : (int32_t)extract_bits_u(buf, len, rep->abs_x.bit_offset, rep->abs_x.bit_size);
                ev.dx = hid_scale_abs(raw_x, &rep->abs_x, fb_w);
            } else {
                ev.dx = ums_x;
            }
            if (rep->abs_y.present) {
                int32_t raw_y = rep->abs_y.is_signed
                    ? extract_bits_s(buf, len, &rep->abs_y)
                    : (int32_t)extract_bits_u(buf, len, rep->abs_y.bit_offset, rep->abs_y.bit_size);
                ev.dy = hid_scale_abs(raw_y, &rep->abs_y, fb_h);
            } else {
                ev.dy = ums_y;
            }
        } else {
            if (rep->rel_x.present)  ev.dx = (int16_t)extract_bits_s(buf, len, &rep->rel_x);
            if (rep->rel_y.present)  ev.dy = (int16_t)extract_bits_s(buf, len, &rep->rel_y);
        }
        if (rep->wheel_v.present) ev.dz = (int8_t)extract_bits_s(buf, len, &rep->wheel_v);
        if (rep->wheel_h.present) ev.dw = (int8_t)extract_bits_s(buf, len, &rep->wheel_h);
        ums_enqueue_event(&ev);
    }
}

static int
ulpi_alloc_slot(void)
{
    int i;
    for (i = 0; i < (int)USB_MAX_DEVS; i++) {
        if (usb_devs[i].addr == 0)
            return i;
    }
    return -1;
}

static void ulpi_enum_dev __P((u_int8_t speed, const struct ulpi_usb_dev *hub, u_int8_t parent_port, int depth));

static void
ulpi_reset_and_enum_port(const struct ulpi_usb_dev *hub, u_int8_t p,
    u_int16_t ps, int depth)
{
    u_int8_t pst[4] = {0, 0, 0, 0};
    u_int8_t child_spd;
    int t;

    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x03u, 4u, p, NULL, 0u);
    ulpi_delay_ms(50u);
    for (t = 0; t < 15; t++) {
        if (ulpi_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u)
                break;
        }
        ulpi_delay_ms(5u);
    }
    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 20u, p, NULL, 0u);
    ulpi_delay_ms(20u);
    child_spd = (ps & (1u << 10)) ? USB_SPEED_HIGH :
        ((ps & (1u << 9)) ? USB_SPEED_LOW : USB_SPEED_FULL);
    ulpi_enum_dev(child_spd, hub, p, depth);
}

static void
ulpi_enum_dev(u_int8_t speed, const struct ulpi_usb_dev *hub, u_int8_t parent_port, int depth)
{
    int idx;
    struct ulpi_usb_dev *dev;
    u_int8_t ddesc[18], cfg[256];
    u_int16_t tot;
    u_int32_t pos = 0;
    u_int8_t cur_if = 0, cur_alt = 0, cur_cls = 0, cur_sub = 0, cur_prt = 0;
    u_int16_t cur_rlen = 0;
    u_int8_t i;

    if (depth > 3 || (idx = ulpi_alloc_slot()) < 0)
        return;

    dev = &usb_devs[idx];
    bzero(dev, sizeof(*dev));
    dev->speed       = speed;
    dev->ep0_mps     = (speed == USB_SPEED_LOW) ? 8u : 64u;
    dev->parent_addr = hub ? hub->addr : 0u;
    dev->parent_port = parent_port;
    if (ulpi_root_hs && speed != USB_SPEED_HIGH && hub != NULL) {
        if (hub->speed == USB_SPEED_HIGH) {
            dev->tt_hub_addr = hub->addr;
            dev->tt_hub_port = parent_port;
        } else {
            dev->tt_hub_addr = hub->tt_hub_addr;
            dev->tt_hub_port = hub->tt_hub_port;
        }
    }

    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 8u) < 8)
        goto fail;
    if (ddesc[7] >= 8u && ddesc[7] <= 64u)
        dev->ep0_mps = ddesc[7];

    {
        u_int8_t new_addr = (u_int8_t)(idx + 1);
        if (ulpi_ctrl_xfer(dev, 0x00u, 0x05u, new_addr, 0u, NULL, 0u) < 0)
            goto fail;
        dev->addr = new_addr;
    }
    ulpi_delay_ms(4u);

    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 18u) < 18)
        goto fail;
    dev->vid = (u_int16_t)ddesc[8] | ((u_int16_t)ddesc[9] << 8);
    dev->pid = (u_int16_t)ddesc[10] | ((u_int16_t)ddesc[11] << 8);
    if (ddesc[4] == 0x09u)
        dev->is_hub = 1;

    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, 9u) < 9)
        goto fail;
    tot = (u_int16_t)cfg[2] | ((u_int16_t)cfg[3] << 8);
    if (tot > sizeof(cfg)) tot = sizeof(cfg);
    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, tot) < 9)
        goto fail;

    while (pos + 2u <= tot) {
        u_int8_t dlen = cfg[pos], dtype = cfg[pos + 1u];
        if (dlen < 2u || pos + dlen > tot)
            break;
        if (dtype == 4u && dlen >= 9u) {
            cur_if  = cfg[pos + 2u];
            cur_alt = cfg[pos + 3u];
            cur_cls = cfg[pos + 5u];
            cur_sub = cfg[pos + 6u];
            cur_prt = cfg[pos + 7u];
            cur_rlen = 0;
            if (cur_cls == 0x09u) dev->is_hub = 1;
        } else if (dtype == 0x21u && dlen >= 9u && cur_cls == 0x03u && cur_alt == 0u) {
            u_int8_t ndesc = cfg[pos + 5u], d;
            for (d = 0; d < ndesc && (6u + d * 3u + 3u) <= dlen; d++) {
                u_int32_t doff = pos + 6u + d * 3u;
                if (cfg[doff] == 0x22u)
                    cur_rlen = (u_int16_t)cfg[doff + 1u] | ((u_int16_t)cfg[doff + 2u] << 8);
            }
        } else if (dtype == 5u && dlen >= 7u && cur_alt == 0u &&
                   cur_cls == 0x03u && (cfg[pos + 3u] & 3u) == 3u && (cfg[pos + 2u] & 0x80u)) {
            if (dev->hid_ep_count < USB_MAX_HID_EPS) {
                struct ulpi_hid_ep *hep = &dev->hid_eps[dev->hid_ep_count++];
                u_int16_t mps = (u_int16_t)cfg[pos + 4u] | ((u_int16_t)(cfg[pos + 5u] & 7u) << 8);
                bzero(hep, sizeof(*hep));
                hep->active    = 1;
                hep->iface     = cur_if;
                hep->proto     = cur_prt;
                hep->ep_in     = cfg[pos + 2u];
                hep->mps_in    = (mps > 0 && mps <= 64u) ? (u_int8_t)mps : 8u;
                hep->rdesc_len = cur_rlen;
            }
        } else if (dtype == 5u && dlen >= 7u && cur_alt == 0u &&
                   cur_cls == 0x08u && (cur_sub == 0x06u || cur_sub == 0x05u) &&
                   cur_prt == 0x50u && (cfg[pos + 3u] & 3u) == 2u) {
            u_int16_t max_mps = (dev->speed == USB_SPEED_HIGH) ? 512u : 64u;
            u_int16_t mps = (u_int16_t)cfg[pos + 4u] | ((u_int16_t)(cfg[pos + 5u] & 7u) << 8);
            if (mps == 0u || mps > max_mps)
                mps = max_mps;
            if ((cfg[pos + 2u] & 0x80u) != 0u && dev->msc_ep_in == 0u) {
                dev->msc_iface  = cur_if;
                dev->msc_ep_in  = cfg[pos + 2u];
                dev->msc_mps_in = mps;
            } else if ((cfg[pos + 2u] & 0x80u) == 0u && dev->msc_ep_out == 0u) {
                dev->msc_iface   = cur_if;
                dev->msc_ep_out  = cfg[pos + 2u];
                dev->msc_mps_out = mps;
            }
        }
        pos += dlen;
    }

    (void)ulpi_ctrl_xfer(dev, 0x00u, 0x09u, cfg[5], 0u, NULL, 0u);
    ulpi_delay_ms(4u);

    if (dev->msc_ep_in != 0u && dev->msc_ep_out != 0u) {
        int u;
        dev->has_msc = 1u;
        for (u = 0; u < 2; u++) {
            if (ulpi_msc_slots[u] < 0) {
                ulpi_msc_slots[u] = idx;
                printf("umass%d: addr=%u vid=0x%04x pid=0x%04x in=0x%02x(%u) out=0x%02x(%u)\n",
                    u, dev->addr, dev->vid, dev->pid,
                    dev->msc_ep_in, dev->msc_mps_in,
                    dev->msc_ep_out, dev->msc_mps_out);
                break;
            }
        }
    }

    for (i = 0; i < dev->hid_ep_count; i++) {
        struct ulpi_hid_ep *hep = &dev->hid_eps[i];
        static u_int8_t rdesc[512];
        u_int16_t want = (hep->rdesc_len > sizeof(rdesc)) ? (u_int16_t)sizeof(rdesc) : hep->rdesc_len;
        (void)ulpi_ctrl_xfer(dev, 0x21u, 0x0Au, 0u, hep->iface, NULL, 0u);
        if (want > 0u) {
            int got = ulpi_ctrl_xfer(dev, 0x81u, 0x06u, 0x2200u, hep->iface, rdesc, want);
            if (got > 0)
                parse_hid_report_desc(hep, rdesc, (u_int16_t)got);
        }
        printf("ukbd/ums: addr=%u ep=0x%02x vid=0x%04x pid=0x%04x proto=%u rdesc=%u\n",
            dev->addr, hep->ep_in, dev->vid, dev->pid, hep->proto, (unsigned)hep->rdesc_len);
    }

    if (dev->is_hub) {
        u_int8_t hdesc[16];
        u_int8_t nports, p;
        u_int32_t pgood_ms;
        bzero(hdesc, sizeof(hdesc));
        if (ulpi_ctrl_xfer(dev, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) < 7)
            return;
        nports = (hdesc[2] > 7u) ? 7u : hdesc[2];
        dev->hub_ports = nports;
        pgood_ms = (u_int32_t)hdesc[5] * 2u;
        if (pgood_ms < 250u) pgood_ms = 250u;
        for (p = 1u; p <= nports; p++)
            (void)ulpi_ctrl_xfer(dev, 0x23u, 0x03u, 8u, p, NULL, 0u);
        ulpi_delay_ms(pgood_ms);

        for (p = 1u; p <= nports; p++) {
            u_int8_t pst[4] = {0, 0, 0, 0};
            u_int16_t ps;
            if (ulpi_ctrl_xfer(dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            if ((ps & 1u) == 0u)
                continue;
            ulpi_reset_and_enum_port(dev, p, ps, depth + 1);
        }
    }
    return;

fail:
    bzero(dev, sizeof(*dev));
}

static void
ulpi_probe_root_bus(void)
{
    u_int32_t st = PANO_ULPI_STAT;
    u_int32_t ls = (st & PANO_ULPI_STAT_LINE_MASK) >> PANO_ULPI_STAT_LINE_SHIFT;

    if (ls == 0u)
        return;

    PANO_ULPI_CTRL = PANO_ULPI_CTRL_PHY_RST_N;
    (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x50u);
    PANO_ULPI_CTRL = PANO_ULPI_CTRL_PHY_RST_N | PANO_ULPI_CTRL_CHIRP_GO;
    (void)ulpi_wait_idle(80000u);
    if (PANO_ULPI_STAT2 & PANO_ULPI_STAT2_HS_CHIRP_OK) {
        ulpi_root_hs = 1;
        PANO_ULPI_CTRL = PANO_ULPI_CTRL_PHY_RST_N |
                         PANO_ULPI_CTRL_SOF_EN |
                         PANO_ULPI_CTRL_HS_MODE;
        ulpi_delay_ms(10u);
        ulpi_enum_dev(USB_SPEED_HIGH, NULL, 1u, 0);
    } else {
        ulpi_root_hs = 0;
        (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x45u);
        PANO_ULPI_CTRL = PANO_ULPI_CTRL_PHY_RST_N | PANO_ULPI_CTRL_SOF_EN;
        ulpi_delay_ms(20u);
        ulpi_enum_dev(USB_SPEED_FULL, NULL, 1u, 0);
    }
}

static void
ulpi_poll_tick(void *arg)
{
    u_int8_t buf[64];
    int i, j;

    (void)arg;
    if (!ulpi_host_online)
        return;
    if (ulpi_io_busy) {
        timeout(ulpi_poll_tick, NULL, 2);
        return;
    }

    for (i = 0; i < (int)USB_MAX_DEVS; i++) {
        struct ulpi_usb_dev *dev = &usb_devs[i];
        if (dev->addr == 0)
            continue;
        for (j = 0; j < dev->hid_ep_count; j++) {
            struct ulpi_hid_ep *hep = &dev->hid_eps[j];
            int rc;
            if (!hep->active)
                continue;
            rc = ulpi_pkt_xfer(dev, hep->ep_in & 0xFu, ULPI_PID_IN,
                &hep->dt_in, buf, hep->mps_in, 0u);
            if (rc > 0) {
                decode_hid_packet(hep, buf, (u_int32_t)rc);
            } else if (rc == -2) {
                (void)ulpi_ctrl_xfer(dev, 0x02u, 0x01u, 0u, hep->ep_in, NULL, 0u);
                hep->dt_in = 0u;
            }
        }
    }

    ulpi_poll_ticks++;
    if (ulpi_poll_ticks == 25 || (ulpi_poll_ticks % 100) == 0) {
        ulpi_io_busy = 1;
        ulpi_hotplug_scan();
        ulpi_io_busy = 0;
    }
    timeout(ulpi_poll_tick, NULL, 2);
}

void
ulpi_pano_attach(int unit)
{
    u_int32_t gpio_keep;
    int vid_lo, vid_hi;

    if (unit != 0)
        return;

    bzero(usb_devs, sizeof(usb_devs));
    bzero(ulpi_port_retries, sizeof(ulpi_port_retries));
    ulpi_msc_slots[0] = -1;
    ulpi_msc_slots[1] = -1;
    ulpi_io_busy = 0;
    ulpi_root_hs = 0;
    if (PANO_ULPI_ID != PANO_ULPI_ID_MAGIC) {
        printf("ulpi0: controller not present\n");
        return;
    }

    gpio_keep = (PANO_GPIO_OUT & ~(PANO_GPIO_USB_RST_N | PANO_GPIO_UHUB_RST_N)) |
                PANO_GPIO_ETH_RST_N;
    PANO_UHUB_I2C_OUT = 0u;
    PANO_GPIO_OUT     = gpio_keep;
    PANO_ULPI_CTRL    = 0u;
    ulpi_delay_ms(2u);

    PANO_GPIO_OUT  = gpio_keep | PANO_GPIO_USB_RST_N;
    PANO_ULPI_CTRL = PANO_ULPI_CTRL_PHY_RST_N;
    ulpi_delay_ms(5u);

    vid_lo = ulpi_phy_read(0x00u);
    if (vid_lo < 0) {
        printf("ulpi0 at 0x%08x: PHY not ready (polling disabled)\n", PANO_ULPI_BASE);
        return;
    }
    vid_hi = ulpi_phy_read(0x01u);

    (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x45u);
    (void)ulpi_phy_write(ULPI_REG_OTG_CTRL,  0x06u);

    PANO_GPIO_OUT     = gpio_keep | PANO_GPIO_UHUB_RST_N | PANO_GPIO_USB_RST_N;
    PANO_UHUB_I2C_OUT = PANO_UHUB_I2C_SCL_OE_N | PANO_UHUB_I2C_SDA_OE_N;
    ulpi_delay_ms(50u);

    ulpi_host_online = 1;
    ulpi_probe_root_bus();

    printf("ulpi0 at 0x%08x irq 3 (PHY 0x%04x, %s)\n", PANO_ULPI_BASE,
        ((vid_hi & 0xFF) << 8) | (vid_lo & 0xFF),
        ulpi_root_hs ? "HS 480M" : "FS 12M");
    timeout(ulpi_poll_tick, NULL, 2);
}

static int
ulpi_find_child(u_int8_t parent_addr, u_int8_t port)
{
    int i;
    for (i = 0; i < (int)USB_MAX_DEVS; i++) {
        if (usb_devs[i].addr != 0u &&
            usb_devs[i].parent_addr == parent_addr &&
            usb_devs[i].parent_port == port)
            return i;
    }
    return -1;
}

static void
ulpi_detach_subtree(int idx)
{
    u_int8_t addr;
    int c, u;

    if (idx < 0 || idx >= (int)USB_MAX_DEVS || usb_devs[idx].addr == 0u)
        return;

    addr = usb_devs[idx].addr;
    for (c = 0; c < (int)USB_MAX_DEVS; c++) {
        if (c != idx && usb_devs[c].addr != 0u &&
            usb_devs[c].parent_addr == addr)
            ulpi_detach_subtree(c);
    }
    for (u = 0; u < 2; u++) {
        if (ulpi_msc_slots[u] == idx)
            ulpi_msc_slots[u] = -1;
    }
    bzero(&usb_devs[idx], sizeof(usb_devs[idx]));
}

static void
ulpi_hotplug_scan(void)
{
    int i;

    if (usb_devs[0].addr == 0u) {
        ulpi_probe_root_bus();
        return;
    }

    for (i = 0; i < (int)USB_MAX_DEVS; i++) {
        const struct ulpi_usb_dev *hub = &usb_devs[i];
        u_int8_t p;

        if (hub->addr == 0u || !hub->is_hub || hub->hub_ports == 0u)
            continue;

        for (p = 1u; p <= hub->hub_ports && p < 8u; p++) {
            u_int8_t pst[4] = {0, 0, 0, 0};
            u_int16_t ps, pc;
            int child;

            if (ulpi_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            pc = (u_int16_t)pst[2] | ((u_int16_t)pst[3] << 8);
            child = ulpi_find_child(hub->addr, p);

            if ((ps & 1u) == 0u) {
                if (child >= 0)
                    ulpi_detach_subtree(child);
                if (pc & 1u)
                    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
                ulpi_port_retries[i][p] = 0u;
            } else {
                if (child >= 0 && ((pc & 1u) != 0u || (ps & 2u) == 0u)) {
                    if (pc & 1u)
                        (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
                    ulpi_detach_subtree(child);
                    child = -1;
                    ulpi_port_retries[i][p] = 0u;
                }
                if (child < 0 && ulpi_port_retries[i][p] < 5u) {
                    ulpi_reset_and_enum_port(hub, p, ps, 1);
                    if (ulpi_find_child(hub->addr, p) >= 0)
                        ulpi_port_retries[i][p] = 0u;
                    else
                        ulpi_port_retries[i][p]++;
                }
            }
        }
    }
}

int
ulpi_msc_rescan(void)
{
    int i, s, count = 0;

    if (!ulpi_host_online)
        return -1;

    s = spltty();
    ulpi_io_busy = 1;
    splx(s);

    ulpi_hotplug_scan();

    s = spltty();
    ulpi_io_busy = 0;
    splx(s);

    for (i = 0; i < 2; i++) {
        if (ulpi_msc_slots[i] >= 0)
            count++;
    }
    return count;
}

int
ulpi_msc_get_info(int unit, struct ulpi_msc_info *out)
{
    int idx;
    const struct ulpi_usb_dev *dev;

    if (!out)
        return -1;
    bzero(out, sizeof(*out));
    if (unit < 0 || unit >= 2 || !ulpi_host_online)
        return -1;
    idx = ulpi_msc_slots[unit];
    if (idx < 0 || idx >= (int)USB_MAX_DEVS)
        return -1;
    dev = &usb_devs[idx];
    if (!dev->has_msc || dev->addr == 0)
        return -1;

    out->present = 1;
    out->dev_idx = (u_int8_t)idx;
    out->iface   = dev->msc_iface;
    out->ep_in   = dev->msc_ep_in;
    out->ep_out  = dev->msc_ep_out;
    out->mps_in  = dev->msc_mps_in;
    out->mps_out = dev->msc_mps_out;
    out->vid     = dev->vid;
    out->pid     = dev->pid;
    return 0;
}

int
ulpi_msc_ctrl_xfer(int unit, u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex, void *data, u_int16_t wLength)
{
    int idx, s, rc;

    if (unit < 0 || unit >= 2 || !ulpi_host_online)
        return -1;
    idx = ulpi_msc_slots[unit];
    if (idx < 0 || idx >= (int)USB_MAX_DEVS || usb_devs[idx].addr == 0)
        return -1;

    s = spltty();
    ulpi_io_busy = 1;
    splx(s);
    rc = ulpi_ctrl_xfer(&usb_devs[idx], bmRequestType, bRequest, wValue, wIndex,
        data, wLength);
    s = spltty();
    ulpi_io_busy = 0;
    splx(s);
    return rc;
}

int
ulpi_msc_bulk_xfer(int unit, u_int8_t ep, int dir_in, u_int16_t mps,
    u_int8_t *dt_io, void *buf, u_int32_t len)
{
    int idx, s, need_ping = 0;
    u_int16_t max_mps;
    u_int32_t done = 0;

    if (unit < 0 || unit >= 2 || !ulpi_host_online)
        return -1;
    idx = ulpi_msc_slots[unit];
    if (idx < 0 || idx >= (int)USB_MAX_DEVS || usb_devs[idx].addr == 0)
        return -1;

    max_mps = (usb_devs[idx].speed == USB_SPEED_HIGH) ? 512u : 64u;
    if (mps < 8u || mps > max_mps)
        mps = max_mps;

    s = spltty();
    ulpi_io_busy = 1;
    splx(s);

    while (done < len) {
        u_int32_t rem = len - done;
        u_int16_t chunk = (rem > mps) ? mps : (u_int16_t)rem;
        int rc = ulpi_pkt_xfer_ex(&usb_devs[idx], ep & 0xFu,
            dir_in ? ULPI_PID_IN : ULPI_PID_OUT, dt_io,
            (u_int8_t *)buf + done, chunk, 8000000u, &need_ping);
        if (rc == -2) {
            s = spltty();
            ulpi_io_busy = 0;
            splx(s);
            return -2;
        }
        if (rc < 0) {
            s = spltty();
            ulpi_io_busy = 0;
            splx(s);
            return -1;
        }
        done += (u_int32_t)rc;
        if (dir_in && (u_int16_t)rc < chunk)
            break;
    }

    s = spltty();
    ulpi_io_busy = 0;
    splx(s);
    return (int)done;
}

/* -------------------------------------------------------------------------
 * /dev/ukbd0 (major 20)
 * ------------------------------------------------------------------------- */
int
ukbdopen(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    ukbd_open_cnt++;
    return 0;
}

int
ukbdclose(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    if (ukbd_open_cnt > 0)
        ukbd_open_cnt--;
    if (ukbd_open_cnt == 0)
        ukbd_mode = UKBD_MODE_TTY;
    return 0;
}

int
ukbdread(dev_t dev, struct uio *uio, int flag)
{
    int s, error = 0;

    if (minor(dev) != 0)
        return ENXIO;

    s = spltty();
    while (ukbd_head == ukbd_tail) {
        if (flag & (IO_NDELAY | FNONBLOCK)) {
            splx(s);
            return EWOULDBLOCK;
        }
        error = tsleep((caddr_t)&ukbd_ring, PZERO | PCATCH, "ukbd", 0);
        if (error) {
            splx(s);
            return error;
        }
    }
    while (ukbd_head != ukbd_tail && uio->uio_resid >= (int)sizeof(struct ukbd_event)) {
        struct ukbd_event ev = ukbd_ring[ukbd_tail];
        ukbd_tail = (ukbd_tail + 1u) % HID_RING_CAP;
        splx(s);
        error = uiomove((caddr_t)&ev, sizeof(ev), uio);
        s = spltty();
        if (error)
            break;
    }
    splx(s);
    return error;
}

int
ukbdioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    int s;

    if (minor(dev) != 0)
        return ENXIO;
    switch (cmd) {
    case UKBDIOC_SETMODE: {
        int m = *(int *)data;
        if (m != UKBD_MODE_TTY && m != UKBD_MODE_RAW)
            return EINVAL;
        ukbd_mode = m;
        return 0;
    }
    case UKBDIOC_GETMODE:
        *(int *)data = ukbd_mode;
        return 0;
    case UKBDIOC_INJECT: {
        struct ukbd_event *ev = (struct ukbd_event *)data;
        s = spltty();
        ukbd_dispatch_key(ev->usage, ev->modifiers, ev->pressed);
        splx(s);
        return 0;
    }
    default:
        return ENOTTY;
    }
}

int
ukbdselect(dev_t dev, int rw, struct proc *p)
{
    int s, ready = 0;

    if (minor(dev) != 0)
        return 0;
    s = spltty();
    if (rw == FREAD) {
        if (ukbd_head != ukbd_tail)
            ready = 1;
        else
            selrecord(p, &ukbd_sel);
    }
    splx(s);
    return ready;
}

/* -------------------------------------------------------------------------
 * /dev/ums0 (major 21)
 * ------------------------------------------------------------------------- */
int
umsopen(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    ums_open_cnt++;
    return 0;
}

int
umsclose(dev_t dev, int flag, int mode, struct proc *p)
{
    if (minor(dev) != 0)
        return ENXIO;
    if (ums_open_cnt > 0)
        ums_open_cnt--;
    if (ums_open_cnt == 0)
        ums_proto = UMS_PROTO_EVENT;
    return 0;
}

int
umsread(dev_t dev, struct uio *uio, int flag)
{
    int s, error = 0;
    int esz = (ums_proto == UMS_PROTO_IMPS2) ? 4 : (int)sizeof(struct ums_event);

    if (minor(dev) != 0)
        return ENXIO;

    s = spltty();
    while (ums_head == ums_tail) {
        if (flag & (IO_NDELAY | FNONBLOCK)) {
            splx(s);
            return EWOULDBLOCK;
        }
        error = tsleep((caddr_t)&ums_ring, PZERO | PCATCH, "ums", 0);
        if (error) {
            splx(s);
            return error;
        }
    }
    while (ums_head != ums_tail && uio->uio_resid >= esz) {
        struct ums_event ev = ums_ring[ums_tail];
        ums_tail = (ums_tail + 1u) % HID_RING_CAP;
        splx(s);
        if (ums_proto == UMS_PROTO_IMPS2) {
            static int16_t imps2_last_x = 320, imps2_last_y = 240;
            int dx = (int)ev.dx;
            int dy = (int)ev.dy;
            int dy_ps2;
            u_int8_t pkt[4];
            if (ev.flags & UMS_FLAG_ABS) {
                dx = (int)ev.dx - (int)imps2_last_x;
                dy = (int)ev.dy - (int)imps2_last_y;
                imps2_last_x = ev.dx;
                imps2_last_y = ev.dy;
                if (dx > 127) dx = 127;
                if (dx < -127) dx = -127;
                if (dy > 127) dy = 127;
                if (dy < -127) dy = -127;
            }
            dy_ps2 = -dy;
            pkt[0] = (u_int8_t)(0x08u | (ev.buttons & 0x07u) |
                                (dx < 0 ? 0x10u : 0u) |
                                (dy_ps2 < 0 ? 0x20u : 0u));
            pkt[1] = (u_int8_t)(dx & 0xFF);
            pkt[2] = (u_int8_t)(dy_ps2 & 0xFF);
            pkt[3] = (u_int8_t)(ev.dz & 0xFF);
            error = uiomove((caddr_t)pkt, 4, uio);
        } else {
            error = uiomove((caddr_t)&ev, sizeof(ev), uio);
        }
        s = spltty();
        if (error)
            break;
    }
    splx(s);
    return error;
}

int
umsioctl(dev_t dev, u_long cmd, caddr_t data, int flag, struct proc *p)
{
    int s;

    if (minor(dev) != 0)
        return ENXIO;
    switch (cmd) {
    case UMSIOC_SETPROTO: {
        int pr = *(int *)data;
        if (pr != UMS_PROTO_EVENT && pr != UMS_PROTO_IMPS2)
            return EINVAL;
        ums_proto = pr;
        return 0;
    }
    case UMSIOC_GETPOS: {
        struct ums_pos *pos = (struct ums_pos *)data;
        pos->x = ums_x;
        pos->y = ums_y;
        pos->buttons = ums_buttons;
        pos->pad = 0;
        return 0;
    }
    case UMSIOC_INJECT: {
        struct ums_event *ev = (struct ums_event *)data;
        s = spltty();
        ums_enqueue_event(ev);
        splx(s);
        return 0;
    }
    default:
        return ENOTTY;
    }
}

int
umsselect(dev_t dev, int rw, struct proc *p)
{
    int s, ready = 0;

    if (minor(dev) != 0)
        return 0;
    s = spltty();
    if (rw == FREAD) {
        if (ums_head != ums_tail)
            ready = 1;
        else
            selrecord(p, &ums_sel);
    }
    splx(s);
    return ready;
}
