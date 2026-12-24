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

/*
 * Panologic G1 NXP ISP1760BE/ISP1761 + SMSC USB2513 Host Controller Driver.
 * Shares HID report descriptor parsing, /dev/ukbd0, /dev/ums0, and sd0 MSC hooks
 * via <machine/usb_ulpi.h>.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>

#include <machine/machConst.h>
#include <machine/usb_ulpi.h>

#define ISP_REG(off)   (*(volatile u_int32_t *)(PANO_ISP_BASE + (u_int32_t)(off)))
#define ISP_REG16(off) (*(volatile u_int16_t *)(PANO_ISP_BASE + (u_int32_t)(off)))

#define ISP_USBCMD         0x0020u
#define ISP_CONFIGFLAG     0x0060u
#define ISP_PORTSC1        0x0064u
#define ISP_ISO_SKIP       0x0134u
#define ISP_INT_DONE       0x0140u
#define ISP_INT_SKIP       0x0144u
#define ISP_INT_LAST       0x0148u
#define ISP_ATL_DONE       0x0150u
#define ISP_ATL_SKIP       0x0154u
#define ISP_ATL_LAST       0x0158u
#define ISP_HW_MODE_CTRL   0x0300u
#define ISP_CHIP_ID        0x0304u
#define ISP_SCRATCH        0x0308u
#define ISP_SW_RESET       0x030Cu
#define ISP_BUFFER_STATUS  0x0334u
#define ISP_MEMORY_REG     0x033Cu
#define ISP_PORT1_CTRL     0x0374u

#define ISP_INT_PTD0_OFF   0x0800u
#define ISP_ATL_PTD0_OFF   0x0C00u
#define ISP_ATL_PAY_OFF    0x1000u
#define ISP_INT_PAY_OFF    0x2000u

#define TOK_OUT            0u
#define TOK_IN             1u
#define TOK_SETUP          2u

#define EPT_CTRL           0u
#define EPT_BULK           2u
#define EPT_INT            3u

#define USB_SPEED_FULL     0u
#define USB_SPEED_LOW      1u
#define USB_SPEED_HIGH     2u

#define ISP_MAX_DEVS       8u

struct isp_usb_dev {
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

static struct isp_usb_dev isp_devs[ISP_MAX_DEVS];
static int       isp_msc_slots[2] = { -1, -1 };
static volatile int isp_io_busy = 0;
static int       isp_host_online = 0;
static int       isp_poll_ticks = 0;
static u_int32_t isp_int_active_mask = 0u;
static u_int32_t isp_int_done_latch  = 0u;
static u_int8_t  isp_port_retries[ISP_MAX_DEVS][8];

static void isp_hotplug_scan __P((void));

static void
isp_delay_us(u_int32_t us)
{
    u_int32_t t0 = PANO_TIME_US_LO;
    while ((u_int32_t)(PANO_TIME_US_LO - t0) < us)
        ;
}

static void
isp_delay_ms(u_int32_t ms)
{
    isp_delay_us(ms * 1000u);
}

static void
isp_mem_write(u_int16_t off, const void *src, u_int32_t len)
{
    const u_int8_t *p = (const u_int8_t *)src;
    u_int32_t i;
    for (i = 0u; i < len; i += 4u) {
        u_int32_t w = 0u, b;
        for (b = 0u; b < 4u && (i + b) < len; b++)
            w |= ((u_int32_t)p[i + b]) << (b * 8u);
        ISP_REG(off + i) = w;
    }
}

static void
isp_mem_read(u_int16_t off, void *dst, u_int32_t len)
{
    u_int8_t *p = (u_int8_t *)dst;
    u_int16_t base = (u_int16_t)(off & ~7u);
    u_int32_t end  = (u_int32_t)off + len;
    u_int32_t cur;

    ISP_REG(ISP_MEMORY_REG) = (u_int32_t)base;
    isp_delay_us(2u);
    for (cur = base; cur < end; cur += 4u) {
        u_int32_t w = ISP_REG(cur);
        u_int32_t b;
        for (b = 0u; b < 4u; b++) {
            u_int32_t pos = cur + b;
            if (pos >= off && pos < end)
                p[pos - off] = (u_int8_t)(w >> (b * 8u));
        }
    }
}

static void
isp_build_ptd(u_int32_t ptd[8], const struct isp_usb_dev *dev,
    u_int8_t ep, u_int8_t token, u_int8_t ep_type,
    u_int16_t mps, u_int16_t len, u_int8_t dt,
    u_int8_t ping, u_int16_t pay_off, u_int8_t uframe, u_int8_t rl)
{
    u_int32_t split = (dev->speed != USB_SPEED_HIGH) ? 1u : 0u;
    u_int32_t se    = (dev->speed == USB_SPEED_LOW) ? 2u : 0u;
    u_int16_t dsa   = (u_int16_t)((pay_off - 0x0400u) >> 3);

    ptd[0] = 1u |
             (((u_int32_t)len & 0x7FFFu) << 3) |
             (((u_int32_t)mps & 0x7FFu) << 18) |
             (1u << 29) |
             (((u_int32_t)ep & 1u) << 31);

    ptd[1] = (((u_int32_t)ep >> 1) & 7u) |
             (((u_int32_t)dev->addr & 0x7Fu) << 3) |
             (((u_int32_t)token & 3u) << 10) |
             (((u_int32_t)ep_type & 3u) << 12);
    if (split) {
        ptd[1] |= (1u << 14) |
                  ((se & 3u) << 16) |
                  (((u_int32_t)dev->tt_hub_port & 0x7Fu) << 18) |
                  (((u_int32_t)dev->tt_hub_addr & 0x7Fu) << 25);
    }

    ptd[2] = ((u_int32_t)uframe & 0xFFu) |
             (((u_int32_t)dsa & 0xFFFFu) << 8) |
             (((u_int32_t)rl & 0xFu) << 25);

    ptd[3] = (1u << 31) |
             ((dev->speed == USB_SPEED_HIGH && token == TOK_OUT) ? ((u_int32_t)(ping & 1u) << 26) : 0u) |
             (((u_int32_t)dt & 1u) << 25) |
             (3u << 23) |
             (((u_int32_t)rl & 0xFu) << 19);

    ptd[4] = (ep_type == EPT_INT) ? 0x01u : 0u;
    ptd[5] = (split && ep_type == EPT_INT) ? 0xFFu : 0u;
    ptd[6] = 0u;
    ptd[7] = 0u;
}

static int
isp_run_atl(const struct isp_usb_dev *dev, u_int8_t ep, u_int8_t token,
    u_int8_t ep_type, u_int16_t mps, u_int8_t *dt_io,
    void *data, u_int16_t len)
{
    u_int8_t rl   = (dev->speed == USB_SPEED_HIGH) ? 15u : 0u;
    u_int8_t dt   = dt_io ? *dt_io : 0u;
    u_int8_t ping = 0u;
    u_int16_t done = 0u;
    u_int16_t rem  = len;
    u_int8_t *buf  = (u_int8_t *)data;
    u_int32_t t_start = PANO_TIME_US_LO;

    for (;;) {
        u_int32_t ptd[8];
        u_int32_t ptd_rb[4] = {0u, 0u, 0u, 0u};
        u_int32_t t0 = PANO_TIME_US_LO;
        u_int32_t polls = 0u;
        int timed_out = 0;
        u_int32_t dw3;
        u_int16_t xferred;

        isp_build_ptd(ptd, dev, ep, token, ep_type, mps, rem, dt,
            ping, ISP_ATL_PAY_OFF, 0u, rl);

        if (rem > 0u && token != TOK_IN)
            isp_mem_write(ISP_ATL_PAY_OFF, buf + done, rem);

        (void)ISP_REG16(ISP_ATL_DONE);
        isp_mem_write(ISP_ATL_PTD0_OFF + 4u, &ptd[1], 28u);
        ISP_REG(ISP_ATL_PTD0_OFF) = ptd[0];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFEu;
        ISP_REG(ISP_BUFFER_STATUS) |= 0x01u;

        while ((ISP_REG16(ISP_ATL_DONE) & 1u) == 0u) {
            isp_delay_us(20u);
            if ((++polls & 3u) == 0u) {
                isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
                if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u)
                    break;
            }
            if ((u_int32_t)(PANO_TIME_US_LO - t0) > 1000000u) {
                timed_out = 1;
                break;
            }
        }

        isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
        (void)ISP_REG16(ISP_ATL_DONE);
        dw3 = ptd_rb[3];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFFu;
        ISP_REG(ISP_ATL_PTD0_OFF) = 0u;
        ISP_REG(ISP_BUFFER_STATUS) &= ~0x01u;

        dt   = (u_int8_t)((dw3 >> 25) & 1u);
        ping = (u_int8_t)((dw3 >> 26) & 1u);
        if (timed_out) {
            if (dt_io) *dt_io = dt;
            return -1;
        }
        if (dw3 & (1u << 30)) {
            if (dt_io) *dt_io = dt;
            return -2;
        }
        if (dw3 & ((1u << 29) | (1u << 28))) {
            if (dt_io) *dt_io = dt;
            return -3;
        }

        xferred = (u_int16_t)(dw3 & 0x7FFFu);
        if (xferred > rem)
            xferred = rem;
        if (xferred > 0u && token == TOK_IN)
            isp_mem_read(ISP_ATL_PAY_OFF, buf + done, xferred);
        done = (u_int16_t)(done + xferred);
        rem  = (u_int16_t)(rem - xferred);

        if ((dw3 & (1u << 31)) == 0u)
            break;
        if (len > 0u && rem == 0u)
            break;
        if ((u_int32_t)(PANO_TIME_US_LO - t_start) > 5000000u) {
            if (dt_io) *dt_io = dt;
            return -1;
        }
        isp_delay_us(100u);
    }

    if (dt_io)
        *dt_io = dt;
    return (int)done;
}

static int
isp_ctrl_xfer_once(const struct isp_usb_dev *dev,
    u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex,
    void *data, u_int16_t wLength)
{
    u_int8_t setup[8];
    u_int8_t dt = 0u, st_dt = 1u;
    u_int16_t max_chunk, rem;
    u_int8_t *p;
    u_int8_t dir_in;
    int rc;

    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (u_int8_t)(wValue & 0xFFu);
    setup[3] = (u_int8_t)(wValue >> 8);
    setup[4] = (u_int8_t)(wIndex & 0xFFu);
    setup[5] = (u_int8_t)(wIndex >> 8);
    setup[6] = (u_int8_t)(wLength & 0xFFu);
    setup[7] = (u_int8_t)(wLength >> 8);

    rc = isp_run_atl(dev, 0u, TOK_SETUP, EPT_CTRL, dev->ep0_mps, &dt, setup, 8u);
    if (rc < 0)
        return rc;

    max_chunk = (dev->speed != USB_SPEED_HIGH && dev->ep0_mps > 0u)
                ? (u_int16_t)dev->ep0_mps : 512u;
    rem    = wLength;
    p      = (u_int8_t *)data;
    dir_in = (bmRequestType & 0x80u) ? 1u : 0u;
    dt     = 1u;
    while (rem > 0u) {
        u_int16_t chunk = (rem > max_chunk) ? max_chunk : rem;
        rc = isp_run_atl(dev, 0u, dir_in ? TOK_IN : TOK_OUT, EPT_CTRL,
            dev->ep0_mps, &dt, p, chunk);
        if (rc < 0)
            return rc;
        p   += rc;
        rem -= (u_int16_t)rc;
        if ((u_int16_t)rc < chunk)
            break;
    }

    rc = isp_run_atl(dev, 0u, dir_in ? TOK_OUT : TOK_IN, EPT_CTRL,
        dev->ep0_mps, &st_dt, NULL, 0u);
    if (rc < 0)
        return rc;
    return (int)(p - (u_int8_t *)data);
}

static int
isp_ctrl_xfer(const struct isp_usb_dev *dev,
    u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex,
    void *data, u_int16_t wLength)
{
    int attempt, rc = -1;
    for (attempt = 0; attempt < 3; attempt++) {
        rc = isp_ctrl_xfer_once(dev, bmRequestType, bRequest, wValue, wIndex, data, wLength);
        if (rc >= 0)
            return rc;
        isp_delay_ms(5u);
    }
    return rc;
}

static u_int32_t
isp_highest_bit_mask(u_int32_t mask)
{
    u_int32_t last = 1u, i;
    for (i = 0u; i < 32u; i++) {
        if (mask & (1u << i))
            last = (1u << i);
    }
    return last;
}

static void
isp_arm_int_slot(const struct isp_usb_dev *dev, const struct ulpi_hid_ep *hep, u_int8_t slot)
{
    u_int16_t mps, ptd_off, pay_off;
    u_int32_t ptd[8];

    if (!dev || !hep || slot >= 8u)
        return;
    mps = hep->mps_in ? hep->mps_in : 8u;
    if (mps > 64u)
        mps = 64u;
    ptd_off = (u_int16_t)(ISP_INT_PTD0_OFF + (u_int16_t)slot * 32u);
    pay_off = (u_int16_t)(ISP_INT_PAY_OFF + (u_int16_t)slot * 64u);

    isp_build_ptd(ptd, dev, hep->ep_in & 0x0Fu, TOK_IN, EPT_INT,
        mps, mps, hep->dt_in, 0u, pay_off, 0x08u, 0u);
    isp_mem_write((u_int16_t)(ptd_off + 4u), &ptd[1], 28u);
    ISP_REG(ptd_off) = ptd[0];

    isp_int_active_mask |= (1u << slot);
    ISP_REG(ISP_INT_LAST) = isp_highest_bit_mask(isp_int_active_mask);
    ISP_REG(ISP_INT_SKIP) = ~isp_int_active_mask;
    ISP_REG(ISP_BUFFER_STATUS) |= 0x02u;
}

static void
isp_rearm_all_int(void)
{
    int i;
    u_int8_t j, slot = 0u;

    isp_int_active_mask = 0u;
    isp_int_done_latch  = 0u;
    ISP_REG(ISP_INT_SKIP) = 0xFFFFFFFFu;
    ISP_REG(ISP_BUFFER_STATUS) &= ~0x02u;

    for (i = 0; i < (int)ISP_MAX_DEVS && slot < 8u; i++) {
        const struct isp_usb_dev *d = &isp_devs[i];
        if (d->addr == 0u)
            continue;
        for (j = 0u; j < d->hid_ep_count && slot < 8u; j++) {
            if (d->hid_eps[j].active)
                isp_arm_int_slot(d, &d->hid_eps[j], slot++);
        }
    }
}

static int
isp_alloc_slot(void)
{
    int i;
    for (i = 0; i < (int)ISP_MAX_DEVS; i++) {
        if (isp_devs[i].addr == 0u)
            return i;
    }
    return -1;
}

static void isp_enum_dev __P((u_int8_t speed, const struct isp_usb_dev *hub, u_int8_t parent_port, int depth));

static void
isp_reset_and_enum_port(const struct isp_usb_dev *hub, u_int8_t p,
    u_int16_t ps, int depth)
{
    u_int8_t pst[4] = {0, 0, 0, 0};
    u_int8_t child_spd;
    int t;

    (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
    (void)isp_ctrl_xfer(hub, 0x23u, 0x03u, 4u, p, NULL, 0u);
    isp_delay_ms(50u);
    for (t = 0; t < 15; t++) {
        if (isp_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u)
                break;
        }
        isp_delay_ms(5u);
    }
    (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 20u, p, NULL, 0u);
    isp_delay_ms(20u);
    child_spd = (ps & (1u << 10)) ? USB_SPEED_HIGH :
        ((ps & (1u << 9)) ? USB_SPEED_LOW : USB_SPEED_FULL);
    isp_enum_dev(child_spd, hub, p, depth);
}

static void
isp_enum_dev(u_int8_t speed, const struct isp_usb_dev *hub, u_int8_t parent_port, int depth)
{
    int idx;
    struct isp_usb_dev *dev;
    u_int8_t ddesc[18], cfg[256];
    u_int16_t tot;
    u_int32_t pos = 0;
    u_int8_t cur_if = 0, cur_alt = 0, cur_cls = 0, cur_sub = 0, cur_prt = 0;
    u_int16_t cur_rlen = 0;
    u_int8_t i;

    if (depth > 3 || (idx = isp_alloc_slot()) < 0)
        return;

    dev = &isp_devs[idx];
    bzero(dev, sizeof(*dev));
    dev->speed       = speed;
    dev->ep0_mps     = (speed == USB_SPEED_HIGH) ? 64u : 8u;
    dev->parent_addr = hub ? hub->addr : 0u;
    dev->parent_port = parent_port;
    if (speed != USB_SPEED_HIGH && hub != NULL) {
        if (hub->speed == USB_SPEED_HIGH) {
            dev->tt_hub_addr = hub->addr;
            dev->tt_hub_port = parent_port;
        } else {
            dev->tt_hub_addr = hub->tt_hub_addr;
            dev->tt_hub_port = hub->tt_hub_port;
        }
    }

    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 8u) < 8)
        goto fail;
    if (ddesc[7] >= 8u && ddesc[7] <= 64u)
        dev->ep0_mps = ddesc[7];

    {
        u_int8_t new_addr = (u_int8_t)(idx + 1);
        if (isp_ctrl_xfer(dev, 0x00u, 0x05u, new_addr, 0u, NULL, 0u) < 0)
            goto fail;
        dev->addr = new_addr;
    }
    isp_delay_ms(4u);

    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 18u) < 18)
        goto fail;
    dev->vid = (u_int16_t)ddesc[8] | ((u_int16_t)ddesc[9] << 8);
    dev->pid = (u_int16_t)ddesc[10] | ((u_int16_t)ddesc[11] << 8);
    if (ddesc[4] == 0x09u)
        dev->is_hub = 1;

    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, 9u) < 9)
        goto fail;
    tot = (u_int16_t)cfg[2] | ((u_int16_t)cfg[3] << 8);
    if (tot > sizeof(cfg))
        tot = sizeof(cfg);
    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, tot) < 9)
        goto fail;

    while (pos + 2u <= tot) {
        u_int8_t dlen = cfg[pos], dtype = cfg[pos + 1u];
        if (dlen < 2u || pos + dlen > tot)
            break;
        if (dtype == 4u && dlen >= 9u) {
            cur_if   = cfg[pos + 2u];
            cur_alt  = cfg[pos + 3u];
            cur_cls  = cfg[pos + 5u];
            cur_sub  = cfg[pos + 6u];
            cur_prt  = cfg[pos + 7u];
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

    (void)isp_ctrl_xfer(dev, 0x00u, 0x09u, cfg[5], 0u, NULL, 0u);
    isp_delay_ms(4u);

    if (dev->msc_ep_in != 0u && dev->msc_ep_out != 0u) {
        int u;
        dev->has_msc = 1u;
        for (u = 0; u < 2; u++) {
            if (isp_msc_slots[u] < 0) {
                isp_msc_slots[u] = idx;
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
        (void)isp_ctrl_xfer(dev, 0x21u, 0x0Au, 0u, hep->iface, NULL, 0u);
        if (want > 0u) {
            int got = isp_ctrl_xfer(dev, 0x81u, 0x06u, 0x2200u, hep->iface, rdesc, want);
            if (got > 0)
                usb_hid_parse_report_desc(hep, rdesc, (u_int16_t)got);
        }
        printf("ukbd/ums: addr=%u ep=0x%02x vid=0x%04x pid=0x%04x proto=%u rdesc=%u\n",
            dev->addr, hep->ep_in, dev->vid, dev->pid, hep->proto, (unsigned)hep->rdesc_len);
    }

    if (dev->is_hub) {
        u_int8_t hdesc[16];
        u_int8_t nports, p;
        u_int32_t pgood_ms;
        bzero(hdesc, sizeof(hdesc));
        if (isp_ctrl_xfer(dev, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) < 7)
            return;
        nports = (hdesc[2] > 7u) ? 7u : hdesc[2];
        dev->hub_ports = nports;
        pgood_ms = (u_int32_t)hdesc[5] * 2u + 100u;
        if (pgood_ms < 250u) pgood_ms = 250u;
        for (p = 1u; p <= nports; p++)
            (void)isp_ctrl_xfer(dev, 0x23u, 0x03u, 8u, p, NULL, 0u);
        isp_delay_ms(pgood_ms);

        for (p = 1u; p <= nports; p++) {
            u_int8_t pst[4] = {0, 0, 0, 0};
            u_int16_t ps;
            if (isp_ctrl_xfer(dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            if ((ps & 1u) == 0u)
                continue;
            isp_reset_and_enum_port(dev, p, ps, depth + 1);
        }
    }
    return;

fail:
    bzero(dev, sizeof(*dev));
}

static void
isp_probe_root_bus(void)
{
    u_int32_t psc = ISP_REG(ISP_PORTSC1);
    int t;

    if ((psc & 1u) == 0u)
        return;

    ISP_REG(ISP_PORTSC1) = (psc & ~(1u << 2)) | (1u << 8);
    isp_delay_ms(50u);
    ISP_REG(ISP_PORTSC1) &= ~(1u << 8);
    isp_delay_ms(10u);

    for (t = 0; t < 20; t++) {
        psc = ISP_REG(ISP_PORTSC1);
        if (psc & (1u << 2))
            break;
        isp_delay_ms(5u);
    }
    if ((psc & (1u << 2)) == 0u)
        return;
    isp_delay_ms(10u);
    isp_enum_dev(USB_SPEED_HIGH, NULL, 1u, 0);
}

static int
isp_find_child(u_int8_t parent_addr, u_int8_t port)
{
    int i;
    for (i = 0; i < (int)ISP_MAX_DEVS; i++) {
        if (isp_devs[i].addr != 0u &&
            isp_devs[i].parent_addr == parent_addr &&
            isp_devs[i].parent_port == port)
            return i;
    }
    return -1;
}

static void
isp_detach_subtree(int idx)
{
    u_int8_t addr;
    int c, u;

    if (idx < 0 || idx >= (int)ISP_MAX_DEVS || isp_devs[idx].addr == 0u)
        return;

    addr = isp_devs[idx].addr;
    for (c = 0; c < (int)ISP_MAX_DEVS; c++) {
        if (c != idx && isp_devs[c].addr != 0u &&
            isp_devs[c].parent_addr == addr)
            isp_detach_subtree(c);
    }
    for (u = 0; u < 2; u++) {
        if (isp_msc_slots[u] == idx)
            isp_msc_slots[u] = -1;
    }
    bzero(&isp_devs[idx], sizeof(isp_devs[idx]));
}

static void
isp_hotplug_scan(void)
{
    int i, changed = 0;

    if (isp_devs[0].addr == 0u) {
        isp_probe_root_bus();
        isp_rearm_all_int();
        return;
    }

    for (i = 0; i < (int)ISP_MAX_DEVS; i++) {
        const struct isp_usb_dev *hub = &isp_devs[i];
        u_int8_t p;

        if (hub->addr == 0u || !hub->is_hub || hub->hub_ports == 0u)
            continue;

        for (p = 1u; p <= hub->hub_ports && p < 8u; p++) {
            u_int8_t pst[4] = {0, 0, 0, 0};
            u_int16_t ps, pc;
            int child;

            if (isp_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            ps = (u_int16_t)pst[0] | ((u_int16_t)pst[1] << 8);
            pc = (u_int16_t)pst[2] | ((u_int16_t)pst[3] << 8);
            child = isp_find_child(hub->addr, p);

            if ((ps & 1u) == 0u) {
                if (child >= 0) {
                    isp_detach_subtree(child);
                    changed = 1;
                }
                if (pc & 1u)
                    (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
                isp_port_retries[i][p] = 0u;
            } else {
                if (child >= 0 && ((pc & 1u) != 0u || (ps & 2u) == 0u)) {
                    if (pc & 1u)
                        (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
                    isp_detach_subtree(child);
                    child = -1;
                    isp_port_retries[i][p] = 0u;
                    changed = 1;
                }
                if (child < 0 && isp_port_retries[i][p] < 5u) {
                    isp_reset_and_enum_port(hub, p, ps, 1);
                    if (isp_find_child(hub->addr, p) >= 0) {
                        isp_port_retries[i][p] = 0u;
                        changed = 1;
                    } else {
                        isp_port_retries[i][p]++;
                    }
                }
            }
        }
    }

    if (changed)
        isp_rearm_all_int();
}

static void
isp_poll_tick(void *arg)
{
    int i;
    u_int8_t j, slot = 0u;

    (void)arg;
    if (!isp_host_online)
        return;
    if (isp_io_busy) {
        timeout(isp_poll_tick, NULL, 2);
        return;
    }

    if (isp_int_active_mask != 0u) {
        isp_int_done_latch |= ISP_REG(ISP_INT_DONE);
        for (i = 0; i < (int)ISP_MAX_DEVS && slot < 8u; i++) {
            struct isp_usb_dev *dev = &isp_devs[i];
            if (dev->addr == 0u)
                continue;
            for (j = 0u; j < dev->hid_ep_count && slot < 8u; j++) {
                struct ulpi_hid_ep *hep = &dev->hid_eps[j];
                u_int32_t mask, ptd_rb[4] = {0u, 0u, 0u, 0u};
                u_int16_t ptd_off, pay_off;
                int done;

                if (!hep->active)
                    continue;
                mask    = (1u << slot);
                ptd_off = (u_int16_t)(ISP_INT_PTD0_OFF + (u_int16_t)slot * 32u);
                pay_off = (u_int16_t)(ISP_INT_PAY_OFF + (u_int16_t)slot * 64u);
                done    = ((isp_int_done_latch & mask) != 0u);
                if (!done) {
                    isp_mem_read(ptd_off, ptd_rb, 16u);
                    if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u)
                        done = 1;
                }
                if (done) {
                    u_int32_t dw3;
                    isp_int_done_latch &= ~mask;
                    isp_mem_read(ptd_off, ptd_rb, 16u);
                    dw3 = ptd_rb[3];
                    isp_int_active_mask &= ~mask;
                    ISP_REG(ISP_INT_SKIP) = ~isp_int_active_mask;
                    ISP_REG(ptd_off) = 0u;
                    hep->dt_in = (u_int8_t)((dw3 >> 25) & 1u);
                    if (dw3 & (1u << 30)) {
                        (void)isp_ctrl_xfer(dev, 0x02u, 0x01u, 0u, hep->ep_in, NULL, 0u);
                        hep->dt_in = 0u;
                    } else if (!(dw3 & ((1u << 29) | (1u << 28)))) {
                        u_int16_t n = (u_int16_t)(dw3 & 0x7FFFu);
                        if (n > 64u) n = 64u;
                        if (n > 0u) {
                            u_int8_t buf[64];
                            isp_mem_read(pay_off, buf, n);
                            usb_hid_decode_packet(hep, buf, (u_int32_t)n);
                        }
                    }
                    isp_arm_int_slot(dev, hep, slot);
                }
                slot++;
            }
        }
    }

    isp_poll_ticks++;
    if (isp_poll_ticks == 25 || (isp_poll_ticks % 100) == 0) {
        isp_io_busy = 1;
        isp_hotplug_scan();
        isp_io_busy = 0;
    }
    timeout(isp_poll_tick, NULL, 2);
}

void
isp1760_pano_attach(int unit)
{
    u_int32_t gpio_keep, chip_id;
    u_int16_t id16;
    int t;

    if (unit != 0)
        return;

    bzero(isp_devs, sizeof(isp_devs));
    bzero(isp_port_retries, sizeof(isp_port_retries));
    isp_msc_slots[0]    = -1;
    isp_msc_slots[1]    = -1;
    isp_io_busy         = 0;
    isp_int_active_mask = 0u;
    isp_int_done_latch  = 0u;

    if ((PANO_USB_BRIDGE_STAT & PANO_USB_BRIDGE_DCM_OK) == 0u) {
        printf("isp17600: clk_24 DCM not locked\n");
        return;
    }

    gpio_keep = (PANO_GPIO_OUT & ~(PANO_GPIO_USB_RST_N | PANO_GPIO_UHUB_RST_N)) |
                PANO_GPIO_ETH_RST_N;
    PANO_UHUB_I2C_OUT = 0u;
    PANO_GPIO_OUT     = gpio_keep;
    isp_delay_ms(15u);
    PANO_GPIO_OUT     = gpio_keep | PANO_GPIO_UHUB_RST_N;
    isp_delay_ms(10u);
    PANO_UHUB_I2C_OUT = PANO_UHUB_I2C_SCL_OE_N | PANO_UHUB_I2C_SDA_OE_N;
    isp_delay_ms(10u);

    PANO_GPIO_OUT = gpio_keep | PANO_GPIO_UHUB_RST_N | PANO_GPIO_USB_RST_N;
    isp_delay_ms(20u);

    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    chip_id = ISP_REG(ISP_CHIP_ID);
    id16 = (u_int16_t)(chip_id & 0xFFFFu);
    if (id16 != 0x1760u && id16 != 0x1761u) {
        printf("isp17600: unexpected CHIP_ID=0x%08x\n", chip_id);
        return;
    }

    ISP_REG(ISP_SCRATCH) = 0xA55A1234u;
    if (ISP_REG(ISP_SCRATCH) != 0xA55A1234u) {
        printf("isp17600: scratchpad test failed\n");
        return;
    }

    ISP_REG(ISP_SW_RESET) = 0x00000001u;
    isp_delay_ms(20u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    ISP_REG(ISP_HW_MODE_CTRL) = 0x80000000u;
    isp_delay_ms(10u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;

    ISP_REG(ISP_PORT1_CTRL) = 0xFFFF0000u;
    ISP_REG(ISP_PORT1_CTRL) = 0x0000041Eu;

    ISP_REG(ISP_USBCMD) = 0x00000002u;
    for (t = 0; t < 50 && (ISP_REG(ISP_USBCMD) & 2u); t++)
        isp_delay_ms(1u);
    ISP_REG(ISP_USBCMD)     = 0x00000001u;
    ISP_REG(ISP_CONFIGFLAG) = 0x00000001u;
    ISP_REG(ISP_ISO_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_INT_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_ATL_SKIP)   = 0xFFFFFFFFu;
    ISP_REG(ISP_INT_LAST)   = 1u;
    ISP_REG(ISP_ATL_LAST)   = 1u;

    ISP_REG(ISP_PORTSC1) |= (1u << 12);
    isp_delay_ms(50u);

    isp_host_online = 1;
    isp_probe_root_bus();
    isp_rearm_all_int();

    printf("isp17600 at 0x%08x irq 3 (CHIP_ID 0x%08x, USB 2.0)\n",
        PANO_ISP_BASE, chip_id);
    timeout(isp_poll_tick, NULL, 2);
}

int
isp1760_msc_rescan(void)
{
    int i, s, count = 0;

    if (!isp_host_online)
        return -1;

    s = spltty();
    isp_io_busy = 1;
    splx(s);

    isp_hotplug_scan();

    s = spltty();
    isp_io_busy = 0;
    splx(s);

    for (i = 0; i < 2; i++) {
        if (isp_msc_slots[i] >= 0)
            count++;
    }
    return count;
}

int
isp1760_msc_get_info(int unit, struct ulpi_msc_info *out)
{
    int idx;
    const struct isp_usb_dev *dev;

    if (!out)
        return -1;
    bzero(out, sizeof(*out));
    if (unit < 0 || unit >= 2 || !isp_host_online)
        return -1;
    idx = isp_msc_slots[unit];
    if (idx < 0 || idx >= (int)ISP_MAX_DEVS)
        return -1;
    dev = &isp_devs[idx];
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
isp1760_msc_ctrl_xfer(int unit, u_int8_t bmRequestType, u_int8_t bRequest,
    u_int16_t wValue, u_int16_t wIndex, void *data, u_int16_t wLength)
{
    int idx, s, rc;

    if (unit < 0 || unit >= 2 || !isp_host_online)
        return -1;
    idx = isp_msc_slots[unit];
    if (idx < 0 || idx >= (int)ISP_MAX_DEVS || isp_devs[idx].addr == 0)
        return -1;

    s = spltty();
    isp_io_busy = 1;
    splx(s);
    rc = isp_ctrl_xfer(&isp_devs[idx], bmRequestType, bRequest, wValue, wIndex,
        data, wLength);
    s = spltty();
    isp_io_busy = 0;
    splx(s);
    return rc;
}

int
isp1760_msc_bulk_xfer(int unit, u_int8_t ep, int dir_in, u_int16_t mps,
    u_int8_t *dt_io, void *buf, u_int32_t len)
{
    int idx, s;
    u_int16_t max_mps;
    u_int32_t done = 0;

    if (unit < 0 || unit >= 2 || !isp_host_online)
        return -1;
    idx = isp_msc_slots[unit];
    if (idx < 0 || idx >= (int)ISP_MAX_DEVS || isp_devs[idx].addr == 0)
        return -1;

    max_mps = (isp_devs[idx].speed == USB_SPEED_HIGH) ? 512u : 64u;
    if (mps < 8u || mps > max_mps)
        mps = max_mps;

    s = spltty();
    isp_io_busy = 1;
    splx(s);

    while (done < len) {
        u_int16_t chunk = (u_int16_t)((len - done > 4096u) ? 4096u : (len - done));
        int rc = isp_run_atl(&isp_devs[idx], ep & 0x0Fu, dir_in ? TOK_IN : TOK_OUT,
            EPT_BULK, mps, dt_io, (u_int8_t *)buf + done, chunk);
        if (rc == -2) {
            s = spltty();
            isp_io_busy = 0;
            splx(s);
            return -2;
        }
        if (rc < 0) {
            s = spltty();
            isp_io_busy = 0;
            splx(s);
            return -1;
        }
        done += (u_int32_t)rc;
        if (dir_in && (u_int16_t)rc < chunk)
            break;
    }

    s = spltty();
    isp_io_busy = 0;
    splx(s);
    return (int)done;
}
