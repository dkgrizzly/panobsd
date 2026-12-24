// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot ULPI USB2514 Hub + USB HID Keyboard Driver (Boot & Report Descriptors)

#include "usb_kbd.h"
#include "libc_min.h"
#include "../rom/panovnc_regs.h"

#define ULPI_PID_OUT        0x1u
#define ULPI_PID_ACK        0x2u
#define ULPI_PID_DATA0      0x3u
#define ULPI_PID_IN         0x9u
#define ULPI_PID_NAK        0xAu
#define ULPI_PID_DATA1      0xBu
#define ULPI_PID_SETUP      0xDu
#define ULPI_PID_STALL      0xEu

#define ULPI_REG_FUNC_CTRL  0x04u
#define ULPI_REG_OTG_CTRL   0x0Au

#define USB_SPEED_FULL      0u
#define USB_SPEED_LOW       1u

#define USB_MAX_DEVS        8u
#define USB_MAX_KBD_EPS     4u
#define HID_MAX_REPORTS     8u
#define KBD_RING_CAP        64u

#define KBD_POLL_US         10000u   // 10 ms HID endpoint poll interval
#define KBD_RESCAN_US       1000000u // 1 s hot-plug port rescan when no kbd attached

struct kbd_report_fmt {
    uint8_t  report_id;
    uint8_t  is_kbd;
    uint16_t total_bits;
    uint8_t  has_mod_bits;
    uint16_t mod_bit_offset;
    uint16_t key_array_bit_offset;
    uint8_t  key_array_count;
    uint8_t  nkro_present;
    uint8_t  nkro_usage_min;
    uint16_t nkro_bit_offset;
    uint16_t nkro_bit_count;
};

struct kbd_hid_ep {
    uint8_t  active;
    uint8_t  is_kbd;
    uint8_t  iface;
    uint8_t  proto; // 1=boot kbd, 0/other=report descriptor
    uint8_t  ep_in;
    uint8_t  dt_in;
    uint8_t  mps_in;
    uint8_t  has_report_ids;
    uint8_t  report_count;
    uint16_t rdesc_len;
    uint8_t  last_keys[6];
    uint8_t  last_nkro[32];
    struct kbd_report_fmt reports[HID_MAX_REPORTS];
};

struct kbd_usb_dev {
    uint8_t  addr;
    uint8_t  speed;
    uint8_t  ep0_mps;
    uint8_t  parent_addr;
    uint8_t  parent_port;
    uint8_t  is_hub;
    uint8_t  hub_ports;
    uint8_t  ep_count;
    uint8_t  has_msc;
    uint8_t  msc_iface;
    uint8_t  msc_ep_in;
    uint8_t  msc_ep_out;
    uint16_t msc_mps_in;
    uint16_t msc_mps_out;
    uint16_t vid;
    uint16_t pid;
    struct kbd_hid_ep eps[USB_MAX_KBD_EPS];
};

static struct kbd_usb_dev g_devs[USB_MAX_DEVS];
static char               g_ring[KBD_RING_CAP];
static uint32_t           g_ring_head = 0u;
static uint32_t           g_ring_tail = 0u;
static int                g_caps_lock = 0;
static int                g_kbd_cnt   = 0;
static int                g_msc_slot  = -1;

#ifndef PANOBOOT_HOST_TEST
static int                g_usb_online    = 0;
static uint32_t           g_last_poll_us  = 0u;
static uint32_t           g_last_scan_us  = 0u;
#endif

static void ring_push_char(char c)
{
    uint32_t next = (g_ring_head + 1u) % KBD_RING_CAP;
    if (next == g_ring_tail)
        g_ring_tail = (g_ring_tail + 1u) % KBD_RING_CAP;
    g_ring[g_ring_head] = c;
    g_ring_head = next;
}

void usb_kbd_reset_state(void)
{
    memset(g_devs, 0, sizeof(g_devs));
    memset(g_ring, 0, sizeof(g_ring));
    g_ring_head = 0u;
    g_ring_tail = 0u;
    g_caps_lock = 0;
    g_kbd_cnt   = 0;
    g_msc_slot  = -1;
#ifndef PANOBOOT_HOST_TEST
    g_usb_online   = 0;
    g_last_poll_us = 0u;
    g_last_scan_us = 0u;
#endif
}

int usb_kbd_usage_to_ascii(uint8_t usage, uint8_t mods, int caps_lock)
{
    static const char lower_alpha[]  = "abcdefghijklmnopqrstuvwxyz";
    static const char upper_alpha[]  = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    static const char norm_digits[]  = "1234567890";
    static const char shift_digits[] = "!@#$%^&*()";
    static const char norm_punct[]   = "\r\x1b\b\t -=[]\\`;'`,./";
    static const char shift_punct[]  = "\r\x1b\b\t _+{}|~:\"~<>?";
    static const char keypad_chars[] = "/*-+\r1234567890.";
    int shift = ((mods & 0x22u) != 0u);
    int ctrl  = ((mods & 0x11u) != 0u);

    if (usage >= 0x04u && usage <= 0x1Du) {
        int idx = (int)(usage - 0x04u);
        if (ctrl)
            return idx + 1;
        return (int)(uint8_t)((shift ^ (caps_lock ? 1 : 0)) ? upper_alpha[idx] : lower_alpha[idx]);
    }
    if (usage >= 0x1Eu && usage <= 0x27u)
        return (int)(uint8_t)(shift ? shift_digits[usage - 0x1Eu] : norm_digits[usage - 0x1Eu]);
    if (usage >= 0x28u && usage <= 0x38u)
        return (int)(uint8_t)(shift ? shift_punct[usage - 0x28u] : norm_punct[usage - 0x28u]);
    if (usage == 0x4Cu)
        return 0x7F; // Delete
    if (usage >= 0x54u && usage <= 0x63u)
        return (int)(uint8_t)keypad_chars[usage - 0x54u];
    return 0;
}

static void kbd_dispatch_key(uint8_t usage, uint8_t mods, int pressed)
{
    if (!pressed || usage < 0x04u)
        return;
    if (usage == 0x39u) {
        g_caps_lock ^= 1;
        return;
    }
    int ascii = usb_kbd_usage_to_ascii(usage, mods, g_caps_lock);
    if (ascii > 0)
        ring_push_char((char)ascii);
}

static void decode_key_array_edges(uint8_t last_keys[6], const uint8_t *cur_keys,
                                   uint8_t count, uint8_t mods)
{
    uint8_t i, j;
    for (i = 0u; i < count && i < 6u; i++) {
        uint8_t k = cur_keys[i];
        int seen = 0;
        if (k < 4u)
            continue;
        for (j = 0u; j < 6u; j++) {
            if (last_keys[j] == k) {
                seen = 1;
                break;
            }
        }
        if (!seen)
            kbd_dispatch_key(k, mods, 1);
    }
    for (i = 0u; i < 6u; i++)
        last_keys[i] = (i < count) ? cur_keys[i] : 0u;
}

void usb_kbd_decode_boot_report(uint8_t last_keys[6], const uint8_t *buf, uint32_t len)
{
    if (!last_keys || !buf || len < 3u)
        return;
    uint8_t mods = buf[0];
    uint8_t cur_keys[6];
    memset(cur_keys, 0, sizeof(cur_keys));
    for (uint32_t i = 0u; i < 6u && (i + 2u) < len; i++)
        cur_keys[i] = buf[i + 2u];
    decode_key_array_edges(last_keys, cur_keys, 6u, mods);
}

int usb_kbd_getc_nb(char *out)
{
    if (!out || g_ring_head == g_ring_tail)
        return 0;
    *out = g_ring[g_ring_tail];
    g_ring_tail = (g_ring_tail + 1u) % KBD_RING_CAP;
    return 1;
}

int usb_kbd_count(void)
{
    return g_kbd_cnt;
}

void usb_kbd_set_count(int cnt)
{
    g_kbd_cnt = cnt;
}

#ifdef PANOBOOT_HOST_TEST

void usb_kbd_init(void) { usb_kbd_reset_state(); }
void usb_kbd_poll(void) { }
void usb_host_rescan(void) { }
int  usb_msc_dev_present(void) { return 0; }
int  usb_msc_get_ep_info(uint8_t *iface, uint8_t *ep_in, uint8_t *ep_out,
                         uint16_t *mps_in, uint16_t *mps_out)
{
    (void)iface; (void)ep_in; (void)ep_out; (void)mps_in; (void)mps_out;
    return -1;
}
int  usb_msc_ctrl_xfer(uint8_t bmRequestType, uint8_t bRequest,
                       uint16_t wValue, uint16_t wIndex,
                       void *data, uint16_t wLength)
{
    (void)bmRequestType; (void)bRequest; (void)wValue;
    (void)wIndex; (void)data; (void)wLength;
    return -1;
}
int  usb_msc_bulk_xfer(uint8_t ep, int dir_in, uint16_t mps,
                       uint8_t *dt_io, void *buf, uint32_t len)
{
    (void)ep; (void)dir_in; (void)mps; (void)dt_io; (void)buf; (void)len;
    return -1;
}

#elif defined(PANOBOOT_G1)

/* G1 ISP1760BE + USB2513 host transport implemented in usb_isp1760_boot.c */

#else

static void ulpi_delay_us(uint32_t us)
{
    uint32_t t0 = REG_TIME_US_LO;
    while ((uint32_t)(REG_TIME_US_LO - t0) < us)
        ;
}

static void ulpi_delay_ms(uint32_t ms)
{
    ulpi_delay_us(ms * 1000u);
}

static int ulpi_wait_idle(uint32_t timeout_us)
{
    uint32_t t0 = REG_TIME_US_LO;
    while (REG_ULPI_STAT & ULPI_STAT_BUSY) {
        if ((uint32_t)(REG_TIME_US_LO - t0) > timeout_us)
            return -1;
    }
    return 0;
}

static int ulpi_phy_write(uint8_t addr, uint8_t val)
{
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    REG_ULPI_PHY_REG = (((uint32_t)addr & 0x3Fu) << ULPI_PHY_ADDR_SHIFT) | val;
    return ulpi_wait_idle(3000u);
}

static int ulpi_phy_read(uint8_t addr)
{
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    REG_ULPI_PHY_REG = ULPI_PHY_RD |
                       (((uint32_t)addr & 0x3Fu) << ULPI_PHY_ADDR_SHIFT);
    if (ulpi_wait_idle(3000u) != 0)
        return -1;
    return (int)(REG_ULPI_PHY_REG & 0xFFu);
}

static void ulpi_wr_tx(const uint8_t *src, uint32_t len)
{
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t i = 0u; i < words; i++) {
        uint32_t b0 = (i * 4u + 0u < len) ? src[i * 4u + 0u] : 0u;
        uint32_t b1 = (i * 4u + 1u < len) ? src[i * 4u + 1u] : 0u;
        uint32_t b2 = (i * 4u + 2u < len) ? src[i * 4u + 2u] : 0u;
        uint32_t b3 = (i * 4u + 3u < len) ? src[i * 4u + 3u] : 0u;
        ULPI_TX_BUF(i) = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
    }
}

static void ulpi_rd_rx(uint8_t *dst, uint32_t len)
{
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t i = 0u; i < words; i++) {
        uint32_t w = ULPI_RX_BUF(i);
        if (i * 4u + 0u < len) dst[i * 4u + 0u] = (uint8_t)(w & 0xFFu);
        if (i * 4u + 1u < len) dst[i * 4u + 1u] = (uint8_t)((w >> 8) & 0xFFu);
        if (i * 4u + 2u < len) dst[i * 4u + 2u] = (uint8_t)((w >> 16) & 0xFFu);
        if (i * 4u + 3u < len) dst[i * 4u + 3u] = (uint8_t)((w >> 24) & 0xFFu);
    }
}

static int ulpi_pkt_xfer(const struct kbd_usb_dev *dev, uint8_t ep, uint8_t pid,
                         uint8_t *dt_io, void *buf, uint16_t len, uint32_t nak_timeout_us)
{
    uint8_t dt = dt_io ? (*dt_io & 1u) : 0u;
    int has_data = (pid == ULPI_PID_SETUP || pid == ULPI_PID_OUT) ? 1 : 0;
    uint32_t t0 = REG_TIME_US_LO;
    uint32_t naks = 0u, bus_errs = 0u;

    uint32_t ctrl = REG_ULPI_CTRL;
    if (dev && dev->speed == USB_SPEED_LOW)
        ctrl |= ULPI_CTRL_LS_PRE;
    else
        ctrl &= ~ULPI_CTRL_LS_PRE;
    REG_ULPI_CTRL = ctrl;

    if (has_data && len > 0u)
        ulpi_wr_tx((const uint8_t *)buf, len);

    for (;;) {
        if (ulpi_wait_idle(5000u) != 0)
            return -1;
        uint32_t cmd = ((uint32_t)len & ULPI_XFER_LEN_MASK) |
                       (((uint32_t)ep & 0xFu) << ULPI_XFER_EP_SHIFT) |
                       (((uint32_t)(dev ? dev->addr : 0u) & 0x7Fu) << ULPI_XFER_ADDR_SHIFT) |
                       (((uint32_t)pid & 0xFu) << ULPI_XFER_PID_SHIFT) |
                       (dt ? ULPI_XFER_DATA1 : 0u) |
                       (has_data ? ULPI_XFER_HAS_DATA : 0u) |
                       ((pid == ULPI_PID_IN) ? ULPI_XFER_SEND_ACK : 0u);
        REG_ULPI_XFER = cmd;
        if (ulpi_wait_idle(10000u) != 0)
            return -1;

        uint32_t st = REG_ULPI_STAT;
        if ((st & ULPI_STAT_RX_OK) == 0u ||
            (st & (ULPI_STAT_RX_TMO | ULPI_STAT_RX_CRC_ERR)) != 0u) {
            if (nak_timeout_us == 0u)
                return 0;
            if (++bus_errs >= 24u)
                return -1;
            ulpi_delay_us(150u);
            continue;
        }

        uint8_t rx_pid = (uint8_t)((st >> ULPI_STAT_RX_PID_SHIFT) & 0xFu);
        if (rx_pid == ULPI_PID_STALL)
            return -2;
        if (rx_pid == ULPI_PID_NAK) {
            if (nak_timeout_us == 0u)
                return 0;
            bus_errs = 0u;
            if ((uint32_t)(REG_TIME_US_LO - t0) >= nak_timeout_us)
                return -1;
            naks++;
            uint32_t dly = (naks <= 16u) ? 50u : ((naks <= 80u) ? 200u : 1000u);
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
            if (dt_io) *dt_io = (uint8_t)(dt ^ 1u);
            return (int)len;
        } else {
            if (rx_pid != ULPI_PID_DATA0 && rx_pid != ULPI_PID_DATA1) {
                if (nak_timeout_us == 0u) return 0;
                if (++bus_errs >= 24u) return -1;
                ulpi_delay_us(150u);
                continue;
            }
            if (dt_io) {
                uint8_t exp_pid = dt ? ULPI_PID_DATA1 : ULPI_PID_DATA0;
                if (rx_pid != exp_pid) {
                    if (nak_timeout_us == 0u) return 0;
                    if (++bus_errs >= 24u) return -1;
                    ulpi_delay_us(100u);
                    continue;
                }
            }
            uint16_t rx_len = (uint16_t)((st >> ULPI_STAT_RX_LEN_SHIFT) & 0x7Fu);
            if (rx_len > len) rx_len = len;
            if (rx_len > 0u && buf)
                ulpi_rd_rx((uint8_t *)buf, rx_len);
            if (dt_io) *dt_io = (uint8_t)(dt ^ 1u);
            return (int)rx_len;
        }
    }
}

static int ulpi_ctrl_xfer(const struct kbd_usb_dev *dev, uint8_t bmRequestType,
                          uint8_t bRequest, uint16_t wValue, uint16_t wIndex,
                          void *data, uint16_t wLength)
{
    uint8_t setup[8];
    uint8_t dt = 0u;
    setup[0] = bmRequestType;
    setup[1] = bRequest;
    setup[2] = (uint8_t)(wValue & 0xFFu);
    setup[3] = (uint8_t)(wValue >> 8);
    setup[4] = (uint8_t)(wIndex & 0xFFu);
    setup[5] = (uint8_t)(wIndex >> 8);
    setup[6] = (uint8_t)(wLength & 0xFFu);
    setup[7] = (uint8_t)(wLength >> 8);

    int rc = ulpi_pkt_xfer(dev, 0u, ULPI_PID_SETUP, &dt, setup, 8u, 500000u);
    if (rc < 0)
        return rc;

    uint16_t mps = (dev && dev->ep0_mps >= 8u && dev->ep0_mps <= 64u) ? dev->ep0_mps : 64u;
    int dir_in = (bmRequestType & 0x80u) ? 1 : 0;
    uint32_t done = 0u;
    dt = 1u;
    while (done < wLength) {
        uint16_t chunk = (wLength - done > mps) ? mps : (uint16_t)(wLength - done);
        rc = ulpi_pkt_xfer(dev, 0u, dir_in ? ULPI_PID_IN : ULPI_PID_OUT,
                           &dt, (uint8_t *)data + done, chunk, 500000u);
        if (rc < 0)
            return rc;
        done += (uint32_t)rc;
        if ((uint16_t)rc < chunk)
            break;
    }

    dt = 1u;
    rc = ulpi_pkt_xfer(dev, 0u, dir_in ? ULPI_PID_OUT : ULPI_PID_IN, &dt, NULL, 0u, 500000u);
    if (rc < 0)
        return rc;
    return dir_in ? (int)done : (int)wLength;
}

static uint32_t extract_bits_u(const uint8_t *buf, uint32_t len, uint16_t off, uint8_t sz)
{
    uint32_t v = 0u;
    for (uint8_t i = 0u; i < sz; i++) {
        uint32_t bit = off + i;
        uint32_t byte_idx = bit >> 3;
        if (byte_idx < len && ((buf[byte_idx] >> (bit & 7u)) & 1u))
            v |= (1u << i);
    }
    return v;
}

static struct kbd_report_fmt *find_report_slot(struct kbd_hid_ep *hep, uint8_t rep_id)
{
    for (uint8_t i = 0u; i < hep->report_count; i++) {
        if (hep->reports[i].report_id == rep_id)
            return &hep->reports[i];
    }
    if (hep->report_count >= HID_MAX_REPORTS)
        return NULL;
    uint8_t idx = hep->report_count++;
    memset(&hep->reports[idx], 0, sizeof(hep->reports[idx]));
    hep->reports[idx].report_id = rep_id;
    return &hep->reports[idx];
}

static void parse_hid_report_desc(struct kbd_hid_ep *hep, const uint8_t *desc, uint16_t dlen)
{
    struct {
        uint32_t page;
        uint32_t rsize;
        uint32_t rcount;
        uint8_t  rid;
    } g, gstack[4];
    uint32_t usages[32], umin = 0u, umax = 0u;
    uint16_t ucnt = 0u, pos = 0u;
    int has_range = 0, gsp = 0;

    memset(&g, 0, sizeof(g));
    hep->report_count = 0u;
    hep->has_report_ids = 0u;

    while (pos < dlen) {
        uint8_t b = desc[pos++];
        if (b == 0xFEu) {
            if (pos + 2u <= dlen) pos += (uint16_t)(2u + desc[pos]);
            continue;
        }
        uint8_t sz   = (b & 3u) == 3u ? 4u : (b & 3u);
        uint8_t type = (b >> 2) & 3u;
        uint8_t tag  = (b >> 4) & 0xFu;
        if (pos + sz > dlen)
            break;
        uint32_t val = 0u;
        for (uint8_t i = 0u; i < sz; i++)
            val |= ((uint32_t)desc[pos + i]) << (8u * i);
        pos += sz;

        if (type == 1u) {
            switch (tag) {
            case 0x0u: g.page   = val; break;
            case 0x7u: g.rsize  = val; break;
            case 0x8u: g.rid    = (uint8_t)val; break;
            case 0x9u: g.rcount = val; break;
            case 0xAu: if (gsp < 4) gstack[gsp++] = g; break;
            case 0xBu: if (gsp > 0) g = gstack[--gsp]; break;
            default: break;
            }
        } else if (type == 2u) {
            if (tag == 0x0u && ucnt < 32u)
                usages[ucnt++] = (sz <= 2u && (val >> 16) == 0u) ? ((g.page << 16) | val) : val;
            else if (tag == 0x1u) { umin = val; has_range = 1; }
            else if (tag == 0x2u) { umax = val; has_range = 1; }
        } else if (type == 0u) {
            if (tag == 0x8u && g.rsize > 0u && g.rsize <= 32u && g.rcount > 0u && g.rcount <= 256u) {
                struct kbd_report_fmt *rep = find_report_slot(hep, g.rid);
                if (rep) {
                    if (g.rid != 0u) {
                        hep->has_report_ids = 1u;
                        if (rep->total_bits < 8u) rep->total_bits = 8u;
                    }
                    uint16_t base = rep->total_bits;
                    rep->total_bits += (uint16_t)(g.rsize * g.rcount);
                    if (!(val & 1u)) {
                        int is_var = (val & 2u) != 0u;
                        uint16_t gp = (uint16_t)(g.page & 0xFFFFu);
                        if (!is_var && gp == 0x07u && g.rsize == 8u && rep->key_array_count == 0u) {
                            rep->key_array_bit_offset = base;
                            rep->key_array_count = (uint8_t)(g.rcount > 6u ? 6u : g.rcount);
                            rep->is_kbd = 1u;
                        } else if (is_var) {
                            for (uint32_t i = 0u; i < g.rcount; i++) {
                                uint32_t fu = has_range
                                    ? (((umin >> 16) ? umin : ((g.page << 16) | umin)) + i)
                                    : (ucnt ? usages[i < ucnt ? i : ucnt - 1u] : (g.page << 16));
                                uint16_t page = (uint16_t)(fu >> 16);
                                uint16_t u    = (uint16_t)(fu & 0xFFFFu);
                                uint16_t off  = (uint16_t)(base + i * g.rsize);
                                if (has_range && u > (uint16_t)(umax & 0xFFFFu))
                                    u = (uint16_t)(umax & 0xFFFFu);
                                if (page == 0x07u && g.rsize == 1u) {
                                    if (u == 0xE0u && !rep->has_mod_bits && i + 8u <= g.rcount) {
                                        rep->has_mod_bits = 1u;
                                        rep->mod_bit_offset = off;
                                        rep->is_kbd = 1u;
                                    } else if (i == 0u && u <= 0x04u && g.rcount >= 64u && !rep->nkro_present) {
                                        rep->nkro_present = 1u;
                                        rep->nkro_usage_min = (uint8_t)u;
                                        rep->nkro_bit_offset = off;
                                        rep->nkro_bit_count = (uint16_t)(g.rcount > 256u ? 256u : g.rcount);
                                        rep->is_kbd = 1u;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            ucnt = 0u;
            has_range = 0;
        }
    }
}

static void decode_hid_report(struct kbd_hid_ep *hep, const uint8_t *buf, uint32_t len)
{
    if (len == 0u)
        return;

    struct kbd_report_fmt *rep = NULL;
    if (hep->report_count > 0u) {
        uint8_t rid = hep->has_report_ids ? buf[0] : 0u;
        for (uint8_t i = 0u; i < hep->report_count; i++) {
            if (hep->reports[i].report_id == rid) {
                rep = &hep->reports[i];
                break;
            }
        }
    }

    if (!rep) {
        if (hep->proto == 1u && len >= 3u)
            usb_kbd_decode_boot_report(hep->last_keys, buf, len);
        return;
    }

    if (!rep->is_kbd)
        return;

    uint8_t mods = rep->has_mod_bits
        ? (uint8_t)extract_bits_u(buf, len, rep->mod_bit_offset, 8u) : 0u;

    if (rep->key_array_count > 0u) {
        uint8_t cur_keys[6];
        memset(cur_keys, 0, sizeof(cur_keys));
        for (uint8_t i = 0u; i < rep->key_array_count && i < 6u; i++) {
            cur_keys[i] = (uint8_t)extract_bits_u(
                buf, len, (uint16_t)(rep->key_array_bit_offset + i * 8u), 8u);
        }
        decode_key_array_edges(hep->last_keys, cur_keys, rep->key_array_count, mods);
    }

    if (rep->nkro_present) {
        for (uint16_t b = 0u; b < rep->nkro_bit_count && b < 256u; b++) {
            uint8_t bit  = (uint8_t)extract_bits_u(buf, len, (uint16_t)(rep->nkro_bit_offset + b), 1u);
            uint8_t prev = (hep->last_nkro[b >> 3] >> (b & 7u)) & 1u;
            if (bit && !prev)
                kbd_dispatch_key((uint8_t)(rep->nkro_usage_min + b), mods, 1);
            if (bit) hep->last_nkro[b >> 3] |= (uint8_t)(1u << (b & 7u));
            else     hep->last_nkro[b >> 3] &= (uint8_t)~(1u << (b & 7u));
        }
    }
}

static int alloc_dev_slot(void)
{
    for (int i = 0; i < (int)USB_MAX_DEVS; i++) {
        if (g_devs[i].addr == 0u)
            return i;
    }
    return -1;
}

static int find_child(uint8_t parent_addr, uint8_t port)
{
    for (int i = 0; i < (int)USB_MAX_DEVS; i++) {
        if (g_devs[i].addr != 0u &&
            g_devs[i].parent_addr == parent_addr &&
            g_devs[i].parent_port == port)
            return i;
    }
    return -1;
}

static void recount_kbds(void)
{
    int cnt = 0;
    for (int i = 0; i < (int)USB_MAX_DEVS; i++) {
        if (g_devs[i].addr == 0u)
            continue;
        for (uint8_t j = 0u; j < g_devs[i].ep_count; j++) {
            if (g_devs[i].eps[j].active && g_devs[i].eps[j].is_kbd)
                cnt++;
        }
    }
    g_kbd_cnt = cnt;
}

static void detach_subtree(int idx)
{
    if (idx < 0 || idx >= (int)USB_MAX_DEVS || g_devs[idx].addr == 0u)
        return;
    uint8_t addr = g_devs[idx].addr;
    for (int c = 0; c < (int)USB_MAX_DEVS; c++) {
        if (c != idx && g_devs[c].addr != 0u && g_devs[c].parent_addr == addr)
            detach_subtree(c);
    }
    if (g_msc_slot == idx)
        g_msc_slot = -1;
    memset(&g_devs[idx], 0, sizeof(g_devs[idx]));
}

static void enum_dev(uint8_t speed, uint8_t parent_addr, uint8_t parent_port, int depth);

static void reset_and_enum_port(const struct kbd_usb_dev *hub, uint8_t p, uint16_t ps, int depth)
{
    uint8_t pst[4] = {0u, 0u, 0u, 0u};
    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 16u, p, NULL, 0u);
    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x03u, 4u, p, NULL, 0u);
    ulpi_delay_ms(50u);
    for (int t = 0; t < 15; t++) {
        if (ulpi_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) >= 4) {
            ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            if ((ps & (1u << 4)) == 0u && (ps & (1u << 1)) != 0u)
                break;
        }
        ulpi_delay_ms(5u);
    }
    (void)ulpi_ctrl_xfer(hub, 0x23u, 0x01u, 20u, p, NULL, 0u);
    ulpi_delay_ms(20u);
    enum_dev((ps & (1u << 9)) ? USB_SPEED_LOW : USB_SPEED_FULL, hub->addr, p, depth);
}

static void enum_dev(uint8_t speed, uint8_t parent_addr, uint8_t parent_port, int depth)
{
    int idx = alloc_dev_slot();
    if (depth > 3 || idx < 0)
        return;

    struct kbd_usb_dev *dev = &g_devs[idx];
    memset(dev, 0, sizeof(*dev));
    dev->speed       = speed;
    dev->ep0_mps     = (speed == USB_SPEED_LOW) ? 8u : 64u;
    dev->parent_addr = parent_addr;
    dev->parent_port = parent_port;

    uint8_t ddesc[18], cfg[256];
    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 8u) < 8)
        goto fail;
    if (ddesc[7] >= 8u && ddesc[7] <= 64u)
        dev->ep0_mps = ddesc[7];

    uint8_t new_addr = (uint8_t)(idx + 1);
    if (ulpi_ctrl_xfer(dev, 0x00u, 0x05u, new_addr, 0u, NULL, 0u) < 0)
        goto fail;
    dev->addr = new_addr;
    ulpi_delay_ms(4u);

    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0100u, 0u, ddesc, 18u) < 18)
        goto fail;
    dev->vid = (uint16_t)ddesc[8] | ((uint16_t)ddesc[9] << 8);
    dev->pid = (uint16_t)ddesc[10] | ((uint16_t)ddesc[11] << 8);
    if (ddesc[4] == 0x09u)
        dev->is_hub = 1u;

    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, 9u) < 9)
        goto fail;
    uint16_t tot = (uint16_t)cfg[2] | ((uint16_t)cfg[3] << 8);
    if (tot > sizeof(cfg)) tot = sizeof(cfg);
    if (ulpi_ctrl_xfer(dev, 0x80u, 0x06u, 0x0200u, 0u, cfg, tot) < 9)
        goto fail;

    uint32_t pos = 0u;
    uint8_t cur_if = 0u, cur_alt = 0u, cur_cls = 0u, cur_sub = 0u, cur_prt = 0u;
    uint16_t cur_rlen = 0u;
    while (pos + 2u <= tot) {
        uint8_t dlen = cfg[pos], dtype = cfg[pos + 1u];
        if (dlen < 2u || pos + dlen > tot)
            break;
        if (dtype == 4u && dlen >= 9u) {
            cur_if   = cfg[pos + 2u];
            cur_alt  = cfg[pos + 3u];
            cur_cls  = cfg[pos + 5u];
            cur_sub  = cfg[pos + 6u];
            cur_prt  = cfg[pos + 7u];
            cur_rlen = 0u;
            if (cur_cls == 0x09u) dev->is_hub = 1u;
        } else if (dtype == 0x21u && dlen >= 9u && cur_cls == 0x03u && cur_alt == 0u) {
            uint8_t ndesc = cfg[pos + 5u];
            for (uint8_t d = 0u; d < ndesc && (6u + d * 3u + 3u) <= dlen; d++) {
                uint32_t doff = pos + 6u + d * 3u;
                if (cfg[doff] == 0x22u)
                    cur_rlen = (uint16_t)cfg[doff + 1u] | ((uint16_t)cfg[doff + 2u] << 8);
            }
        } else if (dtype == 5u && dlen >= 7u && cur_alt == 0u &&
                   cur_cls == 0x03u && (cfg[pos + 3u] & 3u) == 3u && (cfg[pos + 2u] & 0x80u)) {
            if (dev->ep_count < USB_MAX_KBD_EPS) {
                struct kbd_hid_ep *hep = &dev->eps[dev->ep_count++];
                uint16_t mps = (uint16_t)cfg[pos + 4u] | ((uint16_t)(cfg[pos + 5u] & 7u) << 8);
                memset(hep, 0, sizeof(*hep));
                hep->active    = 1u;
                hep->iface     = cur_if;
                hep->proto     = cur_prt;
                hep->ep_in     = cfg[pos + 2u];
                hep->mps_in    = (mps > 0u && mps <= 64u) ? (uint8_t)mps : 8u;
                hep->rdesc_len = cur_rlen;
            }
        } else if (dtype == 5u && dlen >= 7u && cur_alt == 0u &&
                   cur_cls == 0x08u && (cur_sub == 0x06u || cur_sub == 0x05u) &&
                   cur_prt == 0x50u && (cfg[pos + 3u] & 3u) == 2u) {
            uint16_t mps = (uint16_t)cfg[pos + 4u] | ((uint16_t)(cfg[pos + 5u] & 7u) << 8);
            if (mps == 0u || mps > 64u)
                mps = 64u;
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
        dev->has_msc = 1u;
        if (g_msc_slot < 0)
            g_msc_slot = idx;
    }

    for (uint8_t i = 0u; i < dev->ep_count; i++) {
        struct kbd_hid_ep *hep = &dev->eps[i];
        static uint8_t rdesc[512];
        uint16_t want = (hep->rdesc_len > sizeof(rdesc)) ? (uint16_t)sizeof(rdesc) : hep->rdesc_len;
        (void)ulpi_ctrl_xfer(dev, 0x21u, 0x0Au, 0u, hep->iface, NULL, 0u); // SET_IDLE(0)
        if (want > 0u) {
            int got = ulpi_ctrl_xfer(dev, 0x81u, 0x06u, 0x2200u, hep->iface, rdesc, want);
            if (got > 0)
                parse_hid_report_desc(hep, rdesc, (uint16_t)got);
        }
        if (hep->proto == 1u) {
            hep->is_kbd = 1u;
        } else {
            for (uint8_t r = 0u; r < hep->report_count; r++) {
                if (hep->reports[r].is_kbd)
                    hep->is_kbd = 1u;
            }
        }
    }

    if (dev->is_hub) {
        uint8_t hdesc[16];
        memset(hdesc, 0, sizeof(hdesc));
        if (ulpi_ctrl_xfer(dev, 0xA0u, 0x06u, 0x2900u, 0u, hdesc, 9u) < 7)
            return;
        uint8_t nports = (hdesc[2] > 7u) ? 7u : hdesc[2];
        dev->hub_ports = nports;
        uint32_t pgood_ms = (uint32_t)hdesc[5] * 2u;
        if (pgood_ms < 250u) pgood_ms = 250u;
        for (uint8_t p = 1u; p <= nports; p++)
            (void)ulpi_ctrl_xfer(dev, 0x23u, 0x03u, 8u, p, NULL, 0u);
        ulpi_delay_ms(pgood_ms);

        for (uint8_t p = 1u; p <= nports; p++) {
            uint8_t pst[4] = {0u, 0u, 0u, 0u};
            if (ulpi_ctrl_xfer(dev, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            uint16_t ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            if ((ps & 1u) != 0u)
                reset_and_enum_port(dev, p, ps, depth + 1);
        }
    }
    return;

fail:
    memset(dev, 0, sizeof(*dev));
}

static void probe_root_bus(void)
{
    uint32_t ls = (REG_ULPI_STAT & ULPI_STAT_LINE_MASK) >> ULPI_STAT_LINE_SHIFT;
    if (ls == 0u)
        return;
    REG_ULPI_CTRL = ULPI_CTRL_PHY_RST_N;
    (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x50u);
    ulpi_delay_ms(20u);
    (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x45u);
    REG_ULPI_CTRL = ULPI_CTRL_PHY_RST_N | ULPI_CTRL_SOF_EN;
    ulpi_delay_ms(20u);
    enum_dev(USB_SPEED_FULL, 0u, 1u, 0);
}

static void rescan_ports(void)
{
    if (g_devs[0].addr == 0u) {
        probe_root_bus();
        recount_kbds();
        return;
    }
    for (int i = 0; i < (int)USB_MAX_DEVS; i++) {
        const struct kbd_usb_dev *hub = &g_devs[i];
        if (hub->addr == 0u || !hub->is_hub || hub->hub_ports == 0u)
            continue;
        for (uint8_t p = 1u; p <= hub->hub_ports; p++) {
            uint8_t pst[4] = {0u, 0u, 0u, 0u};
            if (ulpi_ctrl_xfer(hub, 0xA3u, 0x00u, 0u, p, pst, 4u) < 4)
                continue;
            uint16_t ps = (uint16_t)pst[0] | ((uint16_t)pst[1] << 8);
            int child = find_child(hub->addr, p);
            if ((ps & 1u) == 0u) {
                if (child >= 0)
                    detach_subtree(child);
            } else if (child < 0) {
                reset_and_enum_port(hub, p, ps, 1);
            }
        }
    }
    recount_kbds();
}

void usb_kbd_init(void)
{
    if (g_usb_online)
        return;
    usb_kbd_reset_state();
    if (REG_ULPI_ID != ULPI_ID_MAGIC)
        return;

    uint32_t gpio_keep = (REG_GPIO_OUT & ~(GPIO_USB_RST_N | GPIO_UHUB_RST_N)) | GPIO_ETH_RST_N;
    REG_UHUB_I2C_OUT = 0u;
    REG_GPIO_OUT     = gpio_keep;
    REG_ULPI_CTRL    = 0u;
    ulpi_delay_ms(2u);

    REG_GPIO_OUT  = gpio_keep | GPIO_USB_RST_N;
    REG_ULPI_CTRL = ULPI_CTRL_PHY_RST_N;
    ulpi_delay_ms(5u);

    if (ulpi_phy_read(0x00u) < 0)
        return;

    (void)ulpi_phy_write(ULPI_REG_FUNC_CTRL, 0x45u);
    (void)ulpi_phy_write(ULPI_REG_OTG_CTRL,  0x06u);

    REG_GPIO_OUT     = gpio_keep | GPIO_UHUB_RST_N | GPIO_USB_RST_N;
    REG_UHUB_I2C_OUT = UHUB_I2C_SCL_OE_N | UHUB_I2C_SDA_OE_N;
    ulpi_delay_ms(50u);

    g_usb_online = 1;
    probe_root_bus();
    recount_kbds();
    g_last_poll_us = REG_TIME_US_LO;
    g_last_scan_us = g_last_poll_us;
}

void usb_host_rescan(void)
{
    if (!g_usb_online) {
        usb_kbd_init();
        return;
    }
    rescan_ports();
}

int usb_msc_dev_present(void)
{
    if (!g_usb_online || g_msc_slot < 0 || g_msc_slot >= (int)USB_MAX_DEVS)
        return 0;
    const struct kbd_usb_dev *dev = &g_devs[g_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return 0;
    return (int)dev->addr;
}

int usb_msc_get_ep_info(uint8_t *iface, uint8_t *ep_in, uint8_t *ep_out,
                        uint16_t *mps_in, uint16_t *mps_out)
{
    if (!g_usb_online || g_msc_slot < 0 || g_msc_slot >= (int)USB_MAX_DEVS)
        return -1;
    const struct kbd_usb_dev *dev = &g_devs[g_msc_slot];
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
    if (!g_usb_online || g_msc_slot < 0 || g_msc_slot >= (int)USB_MAX_DEVS)
        return -1;
    const struct kbd_usb_dev *dev = &g_devs[g_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return -1;
    return ulpi_ctrl_xfer(dev, bmRequestType, bRequest, wValue, wIndex, data, wLength);
}

int usb_msc_bulk_xfer(uint8_t ep, int dir_in, uint16_t mps,
                      uint8_t *dt_io, void *buf, uint32_t len)
{
    if (!g_usb_online || g_msc_slot < 0 || g_msc_slot >= (int)USB_MAX_DEVS)
        return -1;
    const struct kbd_usb_dev *dev = &g_devs[g_msc_slot];
    if (!dev->has_msc || dev->addr == 0u)
        return -1;
    if (mps < 8u || mps > 64u)
        mps = 64u;

    uint32_t done = 0u;
    while (done < len) {
        uint32_t rem = len - done;
        uint16_t chunk = (rem > mps) ? mps : (uint16_t)rem;
        int rc = ulpi_pkt_xfer(dev, ep & 0xFu,
                               dir_in ? ULPI_PID_IN : ULPI_PID_OUT, dt_io,
                               (uint8_t *)buf + done, chunk, 3000000u);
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
    if (!g_usb_online)
        return;

    uint32_t now = REG_TIME_US_LO;
    if (g_kbd_cnt == 0 && (uint32_t)(now - g_last_scan_us) >= KBD_RESCAN_US) {
        g_last_scan_us = now;
        rescan_ports();
    }
    if ((uint32_t)(now - g_last_poll_us) < KBD_POLL_US)
        return;
    g_last_poll_us = now;

    uint8_t buf[64];
    for (int i = 0; i < (int)USB_MAX_DEVS; i++) {
        struct kbd_usb_dev *dev = &g_devs[i];
        if (dev->addr == 0u)
            continue;
        for (uint8_t j = 0u; j < dev->ep_count; j++) {
            struct kbd_hid_ep *hep = &dev->eps[j];
            if (!hep->active || !hep->is_kbd)
                continue;
            int rc = ulpi_pkt_xfer(dev, hep->ep_in & 0xFu, ULPI_PID_IN,
                                   &hep->dt_in, buf, hep->mps_in, 0u);
            if (rc > 0)
                decode_hid_report(hep, buf, (uint32_t)rc);
        }
    }
}

#endif
