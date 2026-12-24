// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot G1 NXP ISP1760BE + SMSC USB2513 USB Host Driver (HID Keyboard & MSC BOT)

#include "usb_kbd.h"
#include "libc_min.h"
#include "../rom/panovnc_regs.h"

#ifdef PANOBOOT_G1

#define ISP_REG(off)   (*(volatile uint32_t *)(USB_BASE + (uint32_t)(off)))
#define ISP_REG16(off) (*(volatile uint16_t *)(USB_BASE + (uint32_t)(off)))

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
#define ISP_MAX_KBD_EPS    4u
#define KBD_POLL_US        10000u
#define KBD_RESCAN_US      1000000u

typedef struct {
    uint8_t  active;
    uint8_t  iface;
    uint8_t  proto;
    uint8_t  ep_in;
    uint8_t  dt_in;
    uint8_t  interval;
    uint16_t mps_in;
    uint8_t  last_keys[6];
} isp_hid_ep_t;

typedef struct {
    uint8_t  addr;
    uint8_t  speed;
    uint8_t  parent_addr;
    uint8_t  parent_port;
    uint8_t  tt_hub;
    uint8_t  tt_port;
    uint8_t  is_hub;
    uint8_t  hub_ports;
    uint8_t  ep0_mps;
    uint8_t  has_msc;
    uint8_t  msc_iface;
    uint8_t  msc_ep_in;
    uint8_t  msc_ep_out;
    uint16_t msc_mps_in;
    uint16_t msc_mps_out;
    uint8_t  ep_count;
    isp_hid_ep_t eps[ISP_MAX_KBD_EPS];
} isp_usb_dev_t;

static isp_usb_dev_t g_isp_devs[ISP_MAX_DEVS];
static int           g_isp_online     = 0;
static int           g_isp_msc_slot   = -1;
static uint32_t      g_isp_int_mask   = 0u;
static uint32_t      g_isp_int_latch  = 0u;
static uint32_t      g_isp_last_poll  = 0u;
static uint32_t      g_isp_last_scan  = 0u;

static void isp_delay_us(uint32_t us)
{
    uint32_t t0 = REG_TIME_US_LO;
    while ((uint32_t)(REG_TIME_US_LO - t0) < us)
        ;
}

static void isp_delay_ms(uint32_t ms)
{
    isp_delay_us(ms * 1000u);
}

static void isp_mem_write(uint16_t off, const void *src, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)src;
    for (uint32_t i = 0u; i < len; i += 4u) {
        uint32_t w = 0u;
        for (uint32_t b = 0u; b < 4u && (i + b) < len; b++)
            w |= ((uint32_t)p[i + b]) << (b * 8u);
        ISP_REG(off + i) = w;
    }
}

static void isp_mem_read(uint16_t off, void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    uint16_t base = (uint16_t)(off & ~7u);
    uint32_t end  = (uint32_t)off + len;
    ISP_REG(ISP_MEMORY_REG) = (uint32_t)base;
    isp_delay_us(2u);
    for (uint32_t cur = base; cur < end; cur += 4u) {
        uint32_t w = ISP_REG(cur);
        for (uint32_t b = 0u; b < 4u; b++) {
            uint32_t pos = cur + b;
            if (pos >= off && pos < end)
                p[pos - off] = (uint8_t)(w >> (b * 8u));
        }
    }
}

static void isp_build_ptd(uint32_t ptd[8], const isp_usb_dev_t *dev,
                          uint8_t ep, uint8_t token, uint8_t ep_type,
                          uint16_t mps, uint16_t len, uint8_t dt,
                          uint8_t ping, uint16_t pay_off, uint8_t uframe, uint8_t rl)
{
    uint32_t split = (dev->speed != USB_SPEED_HIGH) ? 1u : 0u;
    uint32_t se    = (dev->speed == USB_SPEED_LOW) ? 2u : 0u;
    uint16_t dsa   = (uint16_t)((pay_off - 0x0400u) >> 3);

    ptd[0] = 1u |
             (((uint32_t)len & 0x7FFFu) << 3) |
             (((uint32_t)mps & 0x7FFu) << 18) |
             (1u << 29) |
             (((uint32_t)ep & 1u) << 31);

    ptd[1] = (((uint32_t)ep >> 1) & 7u) |
             (((uint32_t)dev->addr & 0x7Fu) << 3) |
             (((uint32_t)token & 3u) << 10) |
             (((uint32_t)ep_type & 3u) << 12);
    if (split) {
        ptd[1] |= (1u << 14) |
                  ((se & 3u) << 16) |
                  (((uint32_t)dev->tt_port & 0x7Fu) << 18) |
                  (((uint32_t)dev->tt_hub & 0x7Fu) << 25);
    }

    ptd[2] = ((uint32_t)uframe & 0xFFu) |
             (((uint32_t)dsa & 0xFFFFu) << 8) |
             (((uint32_t)rl & 0xFu) << 25);

    ptd[3] = (1u << 31) |
             ((dev->speed == USB_SPEED_HIGH && token == TOK_OUT) ? ((uint32_t)(ping & 1u) << 26) : 0u) |
             (((uint32_t)dt & 1u) << 25) |
             (3u << 23) |
             (((uint32_t)rl & 0xFu) << 19);

    ptd[4] = (ep_type == EPT_INT) ? 0x01u : 0u;
    ptd[5] = (split && ep_type == EPT_INT) ? 0xFFu : 0u;
    ptd[6] = 0u;
    ptd[7] = 0u;
}

static int isp_run_atl(const isp_usb_dev_t *dev, uint8_t ep, uint8_t token,
                       uint8_t ep_type, uint16_t mps, uint8_t *dt_io,
                       void *data, uint16_t len)
{
    uint8_t rl   = (dev->speed == USB_SPEED_HIGH) ? 15u : 0u;
    uint8_t dt   = dt_io ? *dt_io : 0u;
    uint8_t ping = 0u;
    uint16_t done = 0u;
    uint16_t rem  = len;
    uint8_t *buf  = (uint8_t *)data;
    uint32_t t_start = REG_TIME_US_LO;

    for (;;) {
        uint32_t ptd[8];
        isp_build_ptd(ptd, dev, ep, token, ep_type, mps, rem, dt,
                      ping, ISP_ATL_PAY_OFF, 0u, rl);

        if (rem > 0u && token != TOK_IN)
            isp_mem_write(ISP_ATL_PAY_OFF, buf + done, rem);

        (void)ISP_REG16(ISP_ATL_DONE);
        isp_mem_write(ISP_ATL_PTD0_OFF + 4u, &ptd[1], 28u);
        ISP_REG(ISP_ATL_PTD0_OFF) = ptd[0];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFEu;
        ISP_REG(ISP_BUFFER_STATUS) |= 0x01u;

        uint32_t ptd_rb[4] = {0u, 0u, 0u, 0u};
        uint32_t t0 = REG_TIME_US_LO;
        uint32_t polls = 0u;
        int timed_out = 0;
        while ((ISP_REG16(ISP_ATL_DONE) & 1u) == 0u) {
            isp_delay_us(20u);
            if ((++polls & 3u) == 0u) {
                isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
                if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u)
                    break;
            }
            if ((uint32_t)(REG_TIME_US_LO - t0) > 1000000u) {
                timed_out = 1;
                break;
            }
        }

        isp_mem_read(ISP_ATL_PTD0_OFF, ptd_rb, 16u);
        (void)ISP_REG16(ISP_ATL_DONE);
        uint32_t dw3 = ptd_rb[3];
        ISP_REG(ISP_ATL_SKIP) = 0xFFFFFFFFu;
        ISP_REG(ISP_ATL_PTD0_OFF) = 0u;
        ISP_REG(ISP_BUFFER_STATUS) &= ~0x01u;

        dt   = (uint8_t)((dw3 >> 25) & 1u);
        ping = (uint8_t)((dw3 >> 26) & 1u);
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

        uint16_t xferred = (uint16_t)(dw3 & 0x7FFFu);
        if (xferred > rem)
            xferred = rem;
        if (xferred > 0u && token == TOK_IN)
            isp_mem_read(ISP_ATL_PAY_OFF, buf + done, xferred);
        done = (uint16_t)(done + xferred);
        rem  = (uint16_t)(rem - xferred);

        if ((dw3 & (1u << 31)) == 0u)
            break;
        if (len > 0u && rem == 0u)
            break;
        if ((uint32_t)(REG_TIME_US_LO - t_start) > 3000000u) {
            if (dt_io) *dt_io = dt;
            return -1;
        }
        isp_delay_us(100u);
    }

    if (dt_io)
        *dt_io = dt;
    return (int)done;
}

static int isp_ctrl_xfer_once(const isp_usb_dev_t *dev,
                              uint8_t bmRequestType, uint8_t bRequest,
                              uint16_t wValue, uint16_t wIndex,
                              void *data, uint16_t wLength)
{
    uint8_t setup[8];
    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (uint8_t)(wValue & 0xFFu);
    setup[3] = (uint8_t)(wValue >> 8);
    setup[4] = (uint8_t)(wIndex & 0xFFu);
    setup[5] = (uint8_t)(wIndex >> 8);
    setup[6] = (uint8_t)(wLength & 0xFFu);
    setup[7] = (uint8_t)(wLength >> 8);

    uint8_t dt = 0u;
    int rc = isp_run_atl(dev, 0u, TOK_SETUP, EPT_CTRL, dev->ep0_mps, &dt, setup, 8u);
    if (rc < 0)
        return rc;

    uint16_t max_chunk = (dev->speed != USB_SPEED_HIGH && dev->ep0_mps > 0u)
                         ? (uint16_t)dev->ep0_mps : 512u;
    uint16_t rem = wLength;
    uint8_t *p = (uint8_t *)data;
    uint8_t dir_in = (bmRequestType & 0x80u) ? 1u : 0u;
    dt = 1u;
    while (rem > 0u) {
        uint16_t chunk = (rem > max_chunk) ? max_chunk : rem;
        rc = isp_run_atl(dev, 0u, dir_in ? TOK_IN : TOK_OUT, EPT_CTRL,
                         dev->ep0_mps, &dt, p, chunk);
        if (rc < 0)
            return rc;
        p   += rc;
        rem -= (uint16_t)rc;
        if ((uint16_t)rc < chunk)
            break;
    }

    uint8_t st_dt = 1u;
    rc = isp_run_atl(dev, 0u, dir_in ? TOK_OUT : TOK_IN, EPT_CTRL,
                     dev->ep0_mps, &st_dt, NULL, 0u);
    if (rc < 0)
        return rc;
    return (int)(p - (uint8_t *)data);
}

static int isp_ctrl_xfer(const isp_usb_dev_t *dev,
                         uint8_t bmRequestType, uint8_t bRequest,
                         uint16_t wValue, uint16_t wIndex,
                         void *data, uint16_t wLength)
{
    int rc = -1;
    for (int attempt = 0; attempt < 3; attempt++) {
        rc = isp_ctrl_xfer_once(dev, bmRequestType, bRequest, wValue, wIndex, data, wLength);
        if (rc >= 0)
            return rc;
        isp_delay_ms(5u);
    }
    return rc;
}

static uint32_t highest_bit_mask(uint32_t mask)
{
    uint32_t last = 1u;
    for (uint32_t i = 0u; i < 32u; i++) {
        if (mask & (1u << i))
            last = (1u << i);
    }
    return last;
}

static void isp_arm_int_slot(const isp_usb_dev_t *dev, const isp_hid_ep_t *hep, uint8_t slot)
{
    if (!dev || !hep || slot >= 8u)
        return;
    uint16_t mps = hep->mps_in ? hep->mps_in : 8u;
    if (mps > 64u)
        mps = 64u;
    uint16_t ptd_off = (uint16_t)(ISP_INT_PTD0_OFF + (uint16_t)slot * 32u);
    uint16_t pay_off = (uint16_t)(ISP_INT_PAY_OFF + (uint16_t)slot * 64u);
    uint8_t uframe = (dev->speed == USB_SPEED_HIGH) ? 0x08u :
                     ((hep->interval >= 16u) ? 0x40u :
                      ((hep->interval >= 8u) ? 0x20u : 0x08u));

    uint32_t ptd[8];
    isp_build_ptd(ptd, dev, hep->ep_in & 0x0Fu, TOK_IN, EPT_INT,
                  mps, mps, hep->dt_in, 0u, pay_off, uframe, 0u);
    isp_mem_write((uint16_t)(ptd_off + 4u), &ptd[1], 28u);
    ISP_REG(ptd_off) = ptd[0];

    g_isp_int_mask |= (1u << slot);
    ISP_REG(ISP_INT_LAST) = highest_bit_mask(g_isp_int_mask);
    ISP_REG(ISP_INT_SKIP) = ~g_isp_int_mask;
    ISP_REG(ISP_BUFFER_STATUS) |= 0x02u;
}

static void isp_clear_int_slots(void)
{
    g_isp_int_mask  = 0u;
    g_isp_int_latch = 0u;
    ISP_REG(ISP_INT_SKIP) = 0xFFFFFFFFu;
    ISP_REG(ISP_BUFFER_STATUS) &= ~0x02u;
}

static int isp_alloc_slot(void)
{
    for (uint8_t i = 0u; i < ISP_MAX_DEVS; i++) {
        if (g_isp_devs[i].addr == 0u)
            return (int)i;
    }
    return -1;
}

static int isp_find_child(uint8_t hub_addr, uint8_t port)
{
    for (uint8_t i = 0u; i < ISP_MAX_DEVS; i++) {
        if (g_isp_devs[i].addr != 0u &&
            g_isp_devs[i].parent_addr == hub_addr &&
            g_isp_devs[i].parent_port == port)
            return (int)i;
    }
    return -1;
}

static void isp_detach_subtree(int idx)
{
    if (idx < 0 || idx >= (int)ISP_MAX_DEVS)
        return;
    uint8_t addr = g_isp_devs[idx].addr;
    int is_hub = g_isp_devs[idx].is_hub;
    memset(&g_isp_devs[idx], 0, sizeof(g_isp_devs[idx]));
    if (g_isp_msc_slot == idx)
        g_isp_msc_slot = -1;
    if (is_hub && addr != 0u) {
        for (int i = 0; i < (int)ISP_MAX_DEVS; i++) {
            if (g_isp_devs[i].addr != 0u && g_isp_devs[i].parent_addr == addr)
                isp_detach_subtree(i);
        }
    }
}

static void isp_recount_kbds(void)
{
    int cnt = 0;
    uint8_t slot = 0u;
    isp_clear_int_slots();
    for (int i = 0; i < (int)ISP_MAX_DEVS; i++) {
        const isp_usb_dev_t *d = &g_isp_devs[i];
        if (d->addr == 0u)
            continue;
        for (uint8_t j = 0u; j < d->ep_count; j++) {
            if (d->eps[j].active) {
                cnt++;
                if (slot < 8u)
                    isp_arm_int_slot(d, &d->eps[j], slot++);
            }
        }
    }
    usb_kbd_set_count(cnt);
}

static int isp_enum_dev(uint8_t speed, uint8_t parent_addr, uint8_t parent_port,
                        uint8_t tt_hub, uint8_t tt_port, uint8_t depth)
{
    if (depth > 3u)
        return 0;
    int slot_idx = isp_alloc_slot();
    if (slot_idx < 0)
        return 0;

    isp_usb_dev_t *dev = &g_isp_devs[slot_idx];
    memset(dev, 0, sizeof(*dev));
    dev->addr        = 0u;
    dev->speed       = speed;
    dev->parent_addr = parent_addr;
    dev->parent_port = parent_port;
    dev->tt_hub      = tt_hub;
    dev->tt_port     = tt_port;
    dev->ep0_mps     = (speed == USB_SPEED_HIGH) ? 64u : 8u;

    uint8_t ddesc[18];
    memset(ddesc, 0, sizeof(ddesc));
    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 8u) < 8)
        goto fail;
    if (ddesc[7] >= 8u && ddesc[7] <= 64u)
        dev->ep0_mps = ddesc[7];

    uint8_t new_addr = (uint8_t)(slot_idx + 1u);
    if (isp_ctrl_xfer(dev, 0x00u, 0x05u, new_addr, 0u, NULL, 0u) < 0)
        goto fail;
    isp_delay_ms(4u);
    dev->addr = new_addr;

    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 18u) >= 18) {
        if (ddesc[4] == 0x09u)
            dev->is_hub = 1u;
    }

    static uint8_t cfg[512];
    memset(cfg, 0, sizeof(cfg));
    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, 9u) < 9)
        goto fail;
    uint16_t tot = (uint16_t)cfg[2] | ((uint16_t)cfg[3] << 8);
    if (tot > sizeof(cfg))
        tot = (uint16_t)sizeof(cfg);
    if (isp_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, tot) < (int)tot)
        goto fail;

    uint8_t cur_if = 0u, cur_alt = 0u, cur_cls = 0u, cur_sub = 0u, cur_prt = 0u;
    uint32_t pos = 0u;
    while ((pos + 2u) <= tot) {
        uint8_t dlen  = cfg[pos];
        uint8_t dtype = cfg[pos + 1u];
        if (dlen < 2u || (pos + dlen) > tot)
            break;
        if (dtype == 4u && dlen >= 9u) {
            cur_if  = cfg[pos + 2u];
            cur_alt = cfg[pos + 3u];
            cur_cls = cfg[pos + 5u];
            cur_sub = cfg[pos + 6u];
            cur_prt = cfg[pos + 7u];
            if (cur_cls == 0x09u)
                dev->is_hub = 1u;
        } else if (dtype == 5u && dlen >= 7u && cur_alt == 0u) {
            uint8_t ep_addr = cfg[pos + 2u];
            uint8_t bm_attr = cfg[pos + 3u] & 3u;
            uint16_t mps    = (uint16_t)cfg[pos + 4u] | ((uint16_t)(cfg[pos + 5u] & 7u) << 8);
            uint8_t ivl     = cfg[pos + 6u];

            if (cur_cls == 0x08u && (cur_sub == 0x06u || cur_sub == 0x05u) &&
                cur_prt == 0x50u && bm_attr == 2u) {
                dev->msc_iface = cur_if;
                if (ep_addr & 0x80u) {
                    dev->msc_ep_in  = ep_addr;
                    dev->msc_mps_in = mps ? mps : 512u;
                } else {
                    dev->msc_ep_out  = ep_addr;
                    dev->msc_mps_out = mps ? mps : 512u;
                }
            } else if (cur_cls == 0x03u && bm_attr == 3u && (ep_addr & 0x80u) &&
                       cur_prt == 1u && dev->ep_count < ISP_MAX_KBD_EPS) {
                isp_hid_ep_t *hep = &dev->eps[dev->ep_count++];
                memset(hep, 0, sizeof(*hep));
                hep->active   = 1u;
                hep->iface    = cur_if;
                hep->proto    = cur_prt;
                hep->ep_in    = ep_addr;
                hep->interval = ivl;
                hep->mps_in   = (mps > 0u && mps <= 64u) ? mps : 8u;
            }
        }
        pos += dlen;
    }

    (void)isp_ctrl_xfer(dev, 0x00u, 0x09u, cfg[5], 0u, NULL, 0u);
    isp_delay_ms(4u);

    if (dev->msc_ep_in != 0u && dev->msc_ep_out != 0u) {
        dev->has_msc = 1u;
        if (g_isp_msc_slot < 0)
            g_isp_msc_slot = slot_idx;
    }

    for (uint8_t i = 0u; i < dev->ep_count; i++) {
        (void)isp_ctrl_xfer(dev, 0x21u, 0x0Au, 0u, dev->eps[i].iface, NULL, 0u); // SET_IDLE(0)
        (void)isp_ctrl_xfer(dev, 0x21u, 0x0Bu, 0u, dev->eps[i].iface, NULL, 0u); // SET_PROTOCOL(0=Boot)
    }

    if (dev->is_hub) {
        uint8_t hdesc[16];
        memset(hdesc, 0, sizeof(hdesc));
        if (isp_ctrl_xfer(dev, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) < 7)
            return 0;
        uint8_t nports = (hdesc[2] > 7u) ? 7u : hdesc[2];
        dev->hub_ports = nports;
        uint32_t pgood_ms = (uint32_t)hdesc[5] * 2u + 100u;
        if (pgood_ms < 250u) pgood_ms = 250u;
        for (uint8_t p = 1u; p <= nports; p++)
            (void)isp_ctrl_xfer(dev, 0x23u, 0x03u, 8u, p, NULL, 0u);
        isp_delay_ms(pgood_ms);

        for (uint8_t p = 1u; p <= nports; p++) {
            uint8_t pst[4] = {0u, 0u, 0u, 0u};
            if (isp_ctrl_xfer(dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            uint16_t ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            if ((ps & 1u) == 0u)
                continue;
            (void)isp_ctrl_xfer(dev, 0x23u, 0x01u, 16u, p, NULL, 0u);
            (void)isp_ctrl_xfer(dev, 0x23u, 0x03u, 4u, p, NULL, 0u);
            isp_delay_ms(50u);
            for (int t = 0; t < 20; t++) {
                if (isp_ctrl_xfer(dev, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
                    ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
                    if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u)
                        break;
                }
                isp_delay_ms(10u);
            }
            (void)isp_ctrl_xfer(dev, 0x23u, 0x01u, 20u, p, NULL, 0u);
            isp_delay_ms(10u);

            uint8_t cspd = USB_SPEED_FULL;
            if (ps & (1u << 9))       cspd = USB_SPEED_LOW;
            else if (ps & (1u << 10)) cspd = USB_SPEED_HIGH;

            uint8_t c_hub  = (dev->speed == USB_SPEED_HIGH && cspd != USB_SPEED_HIGH) ? dev->addr : dev->tt_hub;
            uint8_t c_port = (dev->speed == USB_SPEED_HIGH && cspd != USB_SPEED_HIGH) ? p : dev->tt_port;
            (void)isp_enum_dev(cspd, dev->addr, p, c_hub, c_port, (uint8_t)(depth + 1u));
        }
    }
    return 0;

fail:
    memset(dev, 0, sizeof(*dev));
    return -1;
}

static void isp_probe_root_bus(void)
{
    uint32_t psc = ISP_REG(ISP_PORTSC1);
    if ((psc & 1u) == 0u)
        return;

    ISP_REG(ISP_PORTSC1) = (psc & ~(1u << 2)) | (1u << 8);
    isp_delay_ms(50u);
    ISP_REG(ISP_PORTSC1) &= ~(1u << 8);
    isp_delay_ms(10u);

    for (int t = 0; t < 20; t++) {
        psc = ISP_REG(ISP_PORTSC1);
        if (psc & (1u << 2))
            break;
        isp_delay_ms(5u);
    }
    if ((psc & (1u << 2)) == 0u)
        return;
    isp_delay_ms(10u);
    (void)isp_enum_dev(USB_SPEED_HIGH, 0u, 1u, 0u, 0u, 0u);
}

static void isp_rescan_ports(void)
{
    if (g_isp_devs[0].addr == 0u) {
        isp_probe_root_bus();
        isp_recount_kbds();
        return;
    }
    for (int i = 0; i < (int)ISP_MAX_DEVS; i++) {
        const isp_usb_dev_t *hub = &g_isp_devs[i];
        if (hub->addr == 0u || !hub->is_hub || hub->hub_ports == 0u)
            continue;
        for (uint8_t p = 1u; p <= hub->hub_ports; p++) {
            uint8_t pst[4] = {0u, 0u, 0u, 0u};
            if (isp_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            uint16_t ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            int child = isp_find_child(hub->addr, p);
            if ((ps & 1u) == 0u) {
                if (child >= 0)
                    isp_detach_subtree(child);
            } else if (child < 0) {
                (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
                (void)isp_ctrl_xfer(hub, 0x23u, 0x03u, 4u, p, NULL, 0u);
                isp_delay_ms(50u);
                for (int t = 0; t < 20; t++) {
                    if (isp_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
                        ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
                        if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u)
                            break;
                    }
                    isp_delay_ms(10u);
                }
                (void)isp_ctrl_xfer(hub, 0x23u, 0x01u, 20u, p, NULL, 0u);
                uint8_t cspd = (ps & (1u << 9)) ? USB_SPEED_LOW :
                               ((ps & (1u << 10)) ? USB_SPEED_HIGH : USB_SPEED_FULL);
                uint8_t c_hub  = (hub->speed == USB_SPEED_HIGH && cspd != USB_SPEED_HIGH) ? hub->addr : hub->tt_hub;
                uint8_t c_port = (hub->speed == USB_SPEED_HIGH && cspd != USB_SPEED_HIGH) ? p : hub->tt_port;
                (void)isp_enum_dev(cspd, hub->addr, p, c_hub, c_port, 1u);
            }
        }
    }
    isp_recount_kbds();
}

void usb_kbd_init(void)
{
    if (g_isp_online)
        return;
    usb_kbd_reset_state();
    memset(g_isp_devs, 0, sizeof(g_isp_devs));
    g_isp_msc_slot = -1;

    if ((REG_USB_BRIDGE_STATUS & USB_BRIDGE_DCM_LOCKED) == 0u)
        return;

    uint32_t gpio_keep = (REG_GPIO_OUT & ~(GPIO_USB_RST_N | GPIO_UHUB_RST_N)) | GPIO_ETH_RST_N;
    REG_UHUB_I2C_OUT = 0u;
    REG_GPIO_OUT     = gpio_keep;
    isp_delay_ms(15u);
    REG_GPIO_OUT     = gpio_keep | GPIO_UHUB_RST_N;
    isp_delay_ms(10u);
    REG_UHUB_I2C_OUT = UHUB_I2C_SCL_OE_N | UHUB_I2C_SDA_OE_N;
    isp_delay_ms(10u);

    REG_GPIO_OUT = gpio_keep | GPIO_UHUB_RST_N | GPIO_USB_RST_N;
    isp_delay_ms(20u);

    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    uint16_t id16 = (uint16_t)(ISP_REG(ISP_CHIP_ID) & 0xFFFFu);
    if (id16 != 0x1760u && id16 != 0x1761u)
        return;

    ISP_REG(ISP_SCRATCH) = 0xA55A1234u;
    if (ISP_REG(ISP_SCRATCH) != 0xA55A1234u)
        return;

    ISP_REG(ISP_SW_RESET) = 0x00000001u;
    isp_delay_ms(20u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;
    ISP_REG(ISP_HW_MODE_CTRL) = 0x80000000u;
    isp_delay_ms(10u);
    ISP_REG(ISP_HW_MODE_CTRL) = 0x00000000u;

    ISP_REG(ISP_PORT1_CTRL) = 0xFFFF0000u;
    ISP_REG(ISP_PORT1_CTRL) = 0x0000041Eu;

    ISP_REG(ISP_USBCMD) = 0x00000002u;
    for (int t = 0; t < 50 && (ISP_REG(ISP_USBCMD) & 2u); t++)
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

    g_isp_online = 1;
    isp_probe_root_bus();
    isp_recount_kbds();
    g_isp_last_poll = REG_TIME_US_LO;
    g_isp_last_scan = g_isp_last_poll;
}

void usb_host_rescan(void)
{
    if (!g_isp_online) {
        usb_kbd_init();
        return;
    }
    isp_rescan_ports();
}

int usb_msc_dev_present(void)
{
    if (!g_isp_online || g_isp_msc_slot < 0 || g_isp_msc_slot >= (int)ISP_MAX_DEVS)
        return 0;
    const isp_usb_dev_t *dev = &g_isp_devs[g_isp_msc_slot];
    return (dev->has_msc && dev->addr != 0u) ? (int)dev->addr : 0;
}

int usb_msc_get_ep_info(uint8_t *iface, uint8_t *ep_in, uint8_t *ep_out,
                        uint16_t *mps_in, uint16_t *mps_out)
{
    if (!g_isp_online || g_isp_msc_slot < 0 || g_isp_msc_slot >= (int)ISP_MAX_DEVS)
        return -1;
    const isp_usb_dev_t *dev = &g_isp_devs[g_isp_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return -1;
    if (iface)   *iface   = dev->msc_iface;
    if (ep_in)   *ep_in   = dev->msc_ep_in;
    if (ep_out)  *ep_out  = dev->msc_ep_out;
    if (mps_in)  *mps_in  = dev->msc_mps_in;
    if (mps_out) *mps_out = dev->msc_mps_out;
    return 0;
}

int usb_msc_ctrl_xfer(uint8_t bmRequestType, uint8_t bRequest,
                      uint16_t wValue, uint16_t wIndex,
                      void *data, uint16_t wLength)
{
    if (!g_isp_online || g_isp_msc_slot < 0 || g_isp_msc_slot >= (int)ISP_MAX_DEVS)
        return -1;
    const isp_usb_dev_t *dev = &g_isp_devs[g_isp_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return -1;
    return isp_ctrl_xfer(dev, bmRequestType, bRequest, wValue, wIndex, data, wLength);
}

int usb_msc_bulk_xfer(uint8_t ep, int dir_in, uint16_t mps,
                      uint8_t *dt_io, void *buf, uint32_t len)
{
    if (!g_isp_online || g_isp_msc_slot < 0 || g_isp_msc_slot >= (int)ISP_MAX_DEVS)
        return -1;
    const isp_usb_dev_t *dev = &g_isp_devs[g_isp_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return -1;
    if (mps == 0u)
        mps = 512u;

    uint8_t *p = (uint8_t *)buf;
    uint32_t done = 0u;
    while (done < len) {
        uint16_t chunk = (uint16_t)((len - done > 4096u) ? 4096u : (len - done));
        int rc = isp_run_atl(dev, ep & 0x0Fu, dir_in ? TOK_IN : TOK_OUT,
                             EPT_BULK, mps, dt_io, p + done, chunk);
        if (rc == -2)
            return -2;
        if (rc < 0)
            return -1;
        done += (uint32_t)rc;
        if (dir_in && (uint16_t)rc < chunk)
            break;
    }
    return (int)done;
}

void usb_kbd_poll(void)
{
    if (!g_isp_online)
        return;

    uint32_t now = REG_TIME_US_LO;
    if (usb_kbd_count() == 0 && (uint32_t)(now - g_isp_last_scan) >= KBD_RESCAN_US) {
        g_isp_last_scan = now;
        isp_rescan_ports();
    }
    if ((uint32_t)(now - g_isp_last_poll) < KBD_POLL_US)
        return;
    g_isp_last_poll = now;

    if (g_isp_int_mask == 0u)
        return;
    g_isp_int_latch |= ISP_REG(ISP_INT_DONE);

    uint8_t slot = 0u;
    for (int i = 0; i < (int)ISP_MAX_DEVS && slot < 8u; i++) {
        isp_usb_dev_t *dev = &g_isp_devs[i];
        if (dev->addr == 0u)
            continue;
        for (uint8_t j = 0u; j < dev->ep_count && slot < 8u; j++) {
            isp_hid_ep_t *hep = &dev->eps[j];
            if (!hep->active)
                continue;
            uint32_t mask = (1u << slot);
            uint16_t ptd_off = (uint16_t)(ISP_INT_PTD0_OFF + (uint16_t)slot * 32u);
            uint16_t pay_off = (uint16_t)(ISP_INT_PAY_OFF + (uint16_t)slot * 64u);
            uint32_t ptd_rb[4] = {0u, 0u, 0u, 0u};
            int done = ((g_isp_int_latch & mask) != 0u);
            if (!done) {
                isp_mem_read(ptd_off, ptd_rb, 16u);
                if ((ptd_rb[0] & 1u) == 0u || (ptd_rb[3] & 0x80000000u) == 0u)
                    done = 1;
            }
            if (done) {
                g_isp_int_latch &= ~mask;
                isp_mem_read(ptd_off, ptd_rb, 16u);
                uint32_t dw3 = ptd_rb[3];
                g_isp_int_mask &= ~mask;
                ISP_REG(ISP_INT_SKIP) = ~g_isp_int_mask;
                ISP_REG(ptd_off) = 0u;
                hep->dt_in = (uint8_t)((dw3 >> 25) & 1u);
                if (!(dw3 & ((1u << 30) | (1u << 29) | (1u << 28)))) {
                    uint16_t n = (uint16_t)(dw3 & 0x7FFFu);
                    if (n > 64u) n = 64u;
                    if (n > 0u) {
                        uint8_t buf[64];
                        isp_mem_read(pay_off, buf, n);
                        usb_kbd_decode_boot_report(hep->last_keys, buf, n);
                    }
                }
                isp_arm_int_slot(dev, hep, slot);
            }
            slot++;
        }
    }
}

#endif /* PANOBOOT_G1 */
