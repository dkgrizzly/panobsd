// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot USB Mass Storage Bulk-Only Transport (BOT) SCSI Reader

#include "usb_msc.h"
#include "usb_kbd.h"
#include "libc_min.h"
#include "../rom/panovnc_regs.h"

#define SECTSIZE 512u

static struct {
    int      ready;
    int      dev_addr;
    uint8_t  iface;
    uint8_t  ep_in;
    uint8_t  ep_out;
    uint16_t mps_in;
    uint16_t mps_out;
    uint8_t  dt_in;
    uint8_t  dt_out;
    uint32_t tag;
    uint32_t total_sectors;
    char     vendor[9];
    char     product[17];
#ifdef PANOBOOT_HOST_TEST
    const uint8_t *host_img;
    uint32_t       host_secs;
#endif
} g_msc;

#ifndef PANOBOOT_HOST_TEST

static void msc_delay_us(uint32_t us)
{
    uint32_t t0 = REG_TIME_US_LO;
    while ((uint32_t)(REG_TIME_US_LO - t0) < us)
        ;
}

static void wr32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void trim_ascii(char *s, int n)
{
    s[n] = '\0';
    for (int i = n - 1; i >= 0; i--) {
        if (s[i] == ' ' || s[i] == '\0')
            s[i] = '\0';
        else
            break;
    }
}

static void msc_clear_halt(uint8_t ep, uint8_t *dt)
{
    (void)usb_msc_ctrl_xfer(0x02u, 0x01u, 0x0000u, ep, NULL, 0u);
    *dt = 0u;
}

static void msc_bot_reset_recovery(void)
{
    (void)usb_msc_ctrl_xfer(0x21u, 0xFFu, 0x0000u, g_msc.iface, NULL, 0u);
    msc_delay_us(100000u);
    msc_clear_halt(g_msc.ep_in, &g_msc.dt_in);
    msc_clear_halt(g_msc.ep_out, &g_msc.dt_out);
}

static int msc_bot_scsi_cmd(const uint8_t *cdb, uint8_t cdb_len,
                            void *data, uint32_t data_len, int dir_in)
{
    uint8_t cbw[31], csw[13];
    memset(cbw, 0, sizeof(cbw));
    wr32le(cbw + 0, 0x43425355u);
    wr32le(cbw + 4, ++g_msc.tag);
    wr32le(cbw + 8, data_len);
    cbw[12] = dir_in ? 0x80u : 0x00u;
    cbw[14] = cdb_len;
    for (uint8_t i = 0u; i < cdb_len && i < 16u; i++)
        cbw[15u + i] = cdb[i];

    int rc = usb_msc_bulk_xfer(g_msc.ep_out, 0, g_msc.mps_out,
                               &g_msc.dt_out, cbw, 31u);
    if (rc < 0) {
        msc_bot_reset_recovery();
        return -1;
    }

    if (data_len > 0u) {
        uint8_t ep   = dir_in ? g_msc.ep_in : g_msc.ep_out;
        uint16_t mps = dir_in ? g_msc.mps_in : g_msc.mps_out;
        uint8_t *dt  = dir_in ? &g_msc.dt_in : &g_msc.dt_out;
        rc = usb_msc_bulk_xfer(ep, dir_in, mps, dt, data, data_len);
        if (rc == -2) {
            msc_clear_halt(ep, dt);
        } else if (rc < 0 || (!dir_in && rc < (int)data_len)) {
            msc_bot_reset_recovery();
            return -1;
        }
    }

    memset(csw, 0, sizeof(csw));
    rc = usb_msc_bulk_xfer(g_msc.ep_in, 1, g_msc.mps_in,
                           &g_msc.dt_in, csw, 13u);
    if (rc == -2) {
        msc_clear_halt(g_msc.ep_in, &g_msc.dt_in);
        rc = usb_msc_bulk_xfer(g_msc.ep_in, 1, g_msc.mps_in,
                               &g_msc.dt_in, csw, 13u);
    }
    if (rc < 13 || rd32le(csw + 0) != 0x53425355u ||
        rd32le(csw + 4) != g_msc.tag || csw[12] == 2u) {
        msc_bot_reset_recovery();
        return -1;
    }
    if (csw[12] != 0u)
        return -(100 + (int)csw[12]);
    return 0;
}

int usb_msc_probe(void)
{
    int addr = usb_msc_dev_present();
    if (addr <= 0) {
        memset(&g_msc, 0, sizeof(g_msc));
        return -1;
    }
    if (g_msc.ready && g_msc.dev_addr == addr)
        return 0;

    memset(&g_msc, 0, sizeof(g_msc));
    if (usb_msc_get_ep_info(&g_msc.iface, &g_msc.ep_in, &g_msc.ep_out,
                            &g_msc.mps_in, &g_msc.mps_out) != 0)
        return -1;
    g_msc.dev_addr = addr;

    uint8_t inq[36], cap[8], sense[18];
    const uint8_t cdb_inq[6]  = { 0x12u, 0u, 0u, 0u, 36u, 0u };
    const uint8_t cdb_tur[6]  = { 0x00u, 0u, 0u, 0u, 0u, 0u };
    const uint8_t cdb_rs[6]   = { 0x03u, 0u, 0u, 0u, 18u, 0u };
    const uint8_t cdb_cap[10] = { 0x25u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u };

    int rc = -1;
    for (int retry = 0; retry < 5; retry++) {
        memset(inq, 0, sizeof(inq));
        rc = msc_bot_scsi_cmd(cdb_inq, 6u, inq, 36u, 1);
        if (rc == 0)
            break;
        (void)msc_bot_scsi_cmd(cdb_rs, 6u, sense, 18u, 1);
        msc_delay_us(20000u);
    }
    if (rc < 0)
        goto fail;

    memcpy(g_msc.vendor, inq + 8, 8u);
    trim_ascii(g_msc.vendor, 8);
    memcpy(g_msc.product, inq + 16, 16u);
    trim_ascii(g_msc.product, 16);

    for (int retry = 0; retry < 10; retry++) {
        if (msc_bot_scsi_cmd(cdb_tur, 6u, NULL, 0u, 0) == 0)
            break;
        (void)msc_bot_scsi_cmd(cdb_rs, 6u, sense, 18u, 1);
        msc_delay_us(20000u);
    }

    rc = -1;
    memset(cap, 0, sizeof(cap));
    for (int retry = 0; retry < 5; retry++) {
        rc = msc_bot_scsi_cmd(cdb_cap, 10u, cap, 8u, 1);
        if (rc == 0)
            break;
        (void)msc_bot_scsi_cmd(cdb_rs, 6u, sense, 18u, 1);
        msc_delay_us(20000u);
    }
    if (rc < 0)
        goto fail;

    uint32_t total = rd32be(cap + 0) + 1u;
    uint32_t bsz   = rd32be(cap + 4);
    if (bsz != SECTSIZE || total == 0u)
        goto fail;

    g_msc.total_sectors = total;
    g_msc.ready = 1;
    return 0;

fail:
    memset(&g_msc, 0, sizeof(g_msc));
    return -1;
}

int usb_msc_rescan(void)
{
    usb_host_rescan();
    int addr = usb_msc_dev_present();
    if (addr <= 0 || addr != g_msc.dev_addr)
        memset(&g_msc, 0, sizeof(g_msc));
    return usb_msc_probe();
}

int usb_msc_read_sectors(uint32_t lba, uint32_t count, void *buf)
{
    if (!g_msc.ready || !buf)
        return -1;
    if (count == 0u)
        return 0;
    if (lba >= g_msc.total_sectors || count > (g_msc.total_sectors - lba))
        return -1;

    uint8_t *ptr = (uint8_t *)buf;
    uint32_t cur = lba;
    uint32_t rem = count;
    while (rem > 0u) {
        uint32_t chunk = (rem > 8u) ? 8u : rem;
        uint8_t cdb[10];
        cdb[0] = 0x28u;
        cdb[1] = 0u;
        cdb[2] = (uint8_t)(cur >> 24);
        cdb[3] = (uint8_t)(cur >> 16);
        cdb[4] = (uint8_t)(cur >> 8);
        cdb[5] = (uint8_t)(cur & 0xFFu);
        cdb[6] = 0u;
        cdb[7] = (uint8_t)(chunk >> 8);
        cdb[8] = (uint8_t)(chunk & 0xFFu);
        cdb[9] = 0u;

        int rc = -1;
        for (int attempt = 0; attempt < 4; attempt++) {
            rc = msc_bot_scsi_cmd(cdb, 10u, ptr, chunk * SECTSIZE, 1);
            if (rc == 0)
                break;
            if (rc <= -100) {
                uint8_t sense[18];
                const uint8_t cdb_rs[6] = { 0x03u, 0u, 0u, 0u, 18u, 0u };
                (void)msc_bot_scsi_cmd(cdb_rs, 6u, sense, 18u, 1);
            }
            msc_delay_us(50000u);
        }
        if (rc < 0)
            return -1;
        cur += chunk;
        ptr += chunk * SECTSIZE;
        rem -= chunk;
    }
    return 0;
}

#else

void usb_msc_set_host_image(const uint8_t *img, uint32_t sectors)
{
    memset(&g_msc, 0, sizeof(g_msc));
    if (img && sectors > 0u) {
        g_msc.ready         = 1;
        g_msc.total_sectors = sectors;
        g_msc.host_img      = img;
        g_msc.host_secs     = sectors;
        strcpy(g_msc.vendor,  "HostMock");
        strcpy(g_msc.product, "USB Disk");
    }
}

int usb_msc_probe(void)  { return g_msc.ready ? 0 : -1; }
int usb_msc_rescan(void) { return g_msc.ready ? 0 : -1; }

int usb_msc_read_sectors(uint32_t lba, uint32_t count, void *buf)
{
    if (!g_msc.ready || !g_msc.host_img || !buf)
        return -1;
    if (lba >= g_msc.host_secs || count > (g_msc.host_secs - lba))
        return -1;
    memcpy(buf, g_msc.host_img + ((size_t)lba * SECTSIZE), (size_t)count * SECTSIZE);
    return 0;
}

#endif

int usb_msc_is_ready(void)           { return g_msc.ready; }
uint32_t usb_msc_total_sectors(void) { return g_msc.total_sectors; }
const char *usb_msc_vendor(void)     { return g_msc.vendor; }
const char *usb_msc_product(void)    { return g_msc.product; }
