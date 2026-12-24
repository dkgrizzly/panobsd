// SPDX-License-Identifier: GPL-3.0-or-later
// Host ASan+UBSan Unit Tests for Stage-2 PanoBoot Modules

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../boot/panoboot/panoboot.h"
#include "../boot/panoboot/libc_min.h"
#include "../boot/panoboot/elf_loader.h"
#include "../boot/panoboot/boot_cfg.h"
#include "../boot/panoboot/spi_flash.h"
#include "../boot/panoboot/spifs.h"
#include "../boot/panoboot/net_boot.h"
#include "../boot/panoboot/usb_kbd.h"
#include "../boot/panoboot/usb_msc.h"
#include "../boot/panoboot/ffs_ro.h"

static int g_host_is_g2 = 1;
int panovnc_host_is_g2(void) { return g_host_is_g2; }

// Simulated up to 16 MB Micron SPI NOR flash (M25P128 on G2, M25P80 1 MB on G1)
#define FLASH_BYTES    (16u * 1024u * 1024u)
#define G1_FLASH_BYTES (1024u * 1024u)
static uint8_t  g_flash[FLASH_BYTES];
static int      g_spi_cs      = 0;
static uint32_t g_spi_byte_ix = 0u;
static uint8_t  g_spi_cmd     = 0u;
static uint32_t g_spi_addr    = 0u;
static uint8_t  g_spi_sr      = 0x1Cu; // BP bits initially set to test clearing
static int      g_spi_wren    = 0;

void host_spi_cs(int assert)
{
    g_spi_cs = assert;
    if (assert) {
        g_spi_byte_ix = 0u;
    } else {
        if (g_spi_cmd == 0x06u)
            g_spi_wren = 1;
        else if (g_spi_cmd == 0x01u || g_spi_cmd == 0xD8u || g_spi_cmd == 0x02u)
            g_spi_wren = 0;
        g_spi_cmd = 0u;
    }
}

uint8_t host_spi_xfer(uint8_t v)
{
    if (!g_spi_cs)
        return 0xFFu;
    uint32_t ix = g_spi_byte_ix++;
    if (ix == 0u) {
        g_spi_cmd = v;
        return 0xFFu;
    }
    switch (g_spi_cmd) {
    case 0xABu:
        return (ix == 4u) ? (g_host_is_g2 ? 0x17u : 0x13u) : 0xFFu;
    case 0x9Fu:
        if (ix == 1u) return 0x20u;
        if (ix == 2u) return 0x20u;
        if (ix == 3u) return g_host_is_g2 ? 0x18u : 0x14u;
        return 0xFFu;
    case 0x05u:
        return g_spi_sr & ~0x01u;
    case 0x01u:
        if (ix == 1u && g_spi_wren)
            g_spi_sr = v & 0x3Cu;
        return 0xFFu;
    case 0x03u:
        if (ix <= 3u) {
            g_spi_addr = ((g_spi_addr << 8) | v) & 0xFFFFFFu;
            return 0xFFu;
        }
        return g_flash[(g_spi_addr++) & ((g_host_is_g2 ? FLASH_BYTES : G1_FLASH_BYTES) - 1u)];
    case 0xD8u:
        if (ix <= 3u) {
            g_spi_addr = ((g_spi_addr << 8) | v) & 0xFFFFFFu;
            if (ix == 3u && g_spi_wren) {
                uint32_t sec_sz = g_host_is_g2 ? G2_FLASH_SECTOR_SIZE : G1_FLASH_SECTOR_SIZE;
                memset(g_flash + (g_spi_addr & ~(sec_sz - 1u)), 0xFF, sec_sz);
            }
        }
        return 0xFFu;
    case 0x02u:
        if (ix <= 3u) {
            g_spi_addr = ((g_spi_addr << 8) | v) & 0xFFFFFFu;
            return 0xFFu;
        }
        if (g_spi_wren) {
            uint32_t page_base = g_spi_addr & ~0xFFu;
            uint32_t in_page   = g_spi_addr & 0xFFu;
            g_flash[page_base + in_page] &= v;
            g_spi_addr = page_base | ((in_page + 1u) & 0xFFu);
        }
        return 0xFFu;
    default:
        return 0xFFu;
    }
}

static void wr16le_h(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32le_h(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint16_t rd16be_h(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32be_h(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static void wr16be_h(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32be_h(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static uint16_t h_ip_csum(const uint8_t *hdr, uint32_t len)
{
    uint32_t s = 0u;
    for (uint32_t i = 0u; i + 1u < len; i += 2u)
        s += rd16be_h(hdr + i);
    while (s >> 16)
        s = (s & 0xFFFFu) + (s >> 16);
    return (uint16_t)(~s & 0xFFFFu);
}

static void build_host_udp_frame(uint8_t *out, uint32_t *out_len,
                                 const uint8_t src_mac[6], const uint8_t dst_mac[6],
                                 uint32_t src_ip, uint32_t dst_ip,
                                 uint16_t sport, uint16_t dport,
                                 const uint8_t *pay, uint32_t plen)
{
    memcpy(out + 0, dst_mac, 6u);
    memcpy(out + 6, src_mac, 6u);
    wr16be_h(out + 12, 0x0800u);
    uint8_t *ip = out + 14;
    memset(ip, 0, 20u);
    ip[0] = 0x45u;
    wr16be_h(ip + 2, (uint16_t)(28u + plen));
    ip[8] = 64u;
    ip[9] = 17u;
    wr32be_h(ip + 12, src_ip);
    wr32be_h(ip + 16, dst_ip);
    wr16be_h(ip + 10, h_ip_csum(ip, 20u));
    uint8_t *udp = ip + 20;
    wr16be_h(udp + 0, sport);
    wr16be_h(udp + 2, dport);
    wr16be_h(udp + 4, (uint16_t)(8u + plen));
    wr16be_h(udp + 6, 0u); // IPv4 UDP checksum 0 valid for injected frame
    if (plen > 0u)
        memcpy(udp + 8, pay, plen);
    *out_len = 14u + 28u + plen;
}

static void test_boot_cfg(void)
{
    panoboot_cfg_t cfg, parsed;
    boot_cfg_defaults(&cfg);
    assert(cfg.timeout == 3u && cfg.autoboot == 1u);
    assert(boot_cfg_set_kv(&cfg, "boot_source", "usb") == 0);
    assert(boot_cfg_set_kv(&cfg, "usb_kernel", "/vmunix.test") == 0);
    assert(boot_cfg_set_kv(&cfg, "usb_ramdisk", "/rd.test") == 0);
    assert(boot_cfg_set_kv(&cfg, "boot_source", "tftp") == 0);
    assert(boot_cfg_set_kv(&cfg, "tftp_server", "192.0.2.10") == 0);
    assert(boot_cfg_set_kv(&cfg, "tftp_port", "6969") == 0);
    assert(boot_cfg_set_kv(&cfg, "bootargs", "console=uart0 root=md0 test=1") == 0);
    assert(boot_cfg_set_kv(&cfg, "boot_source", "bogus") < 0);
    assert(boot_cfg_set_kv(&cfg, "ip", "999.0.0.1") < 0);

    char txt[1024];
    uint32_t tlen = 0u;
    assert(boot_cfg_serialize(&cfg, txt, sizeof(txt), &tlen) == 0);
    boot_cfg_defaults(&parsed);
    assert(boot_cfg_parse(&parsed, txt, tlen) == 0);
    assert(strcmp(parsed.boot_source, "tftp") == 0);
    assert(strcmp(parsed.usb_kernel, "/vmunix.test") == 0);
    assert(strcmp(parsed.usb_ramdisk, "/rd.test") == 0);
    assert(parsed.tftp_server == 0xC000020Au);
    assert(parsed.tftp_port == 6969u);
    assert(strcmp(parsed.bootargs, "console=uart0 root=md0 test=1") == 0);

    const char *ovr = "boot_source=usb\nusb_kernel=/vmunix\nbootargs=console=ttyv0 root=sd0a\n";
    assert(boot_cfg_parse(&parsed, ovr, (uint32_t)strlen(ovr)) == 0);
    assert(strcmp(parsed.boot_source, "usb") == 0);
    assert(strcmp(parsed.usb_kernel, "/vmunix") == 0);
    assert(strcmp(parsed.bootargs, "console=ttyv0 root=sd0a") == 0);
    printf("PASS: test_boot_cfg\n");
}

static void test_elf_loader(void)
{
    uint8_t elf[512];
    memset(elf, 0, sizeof(elf));
    elf[0] = 0x7Fu; elf[1] = 'E'; elf[2] = 'L'; elf[3] = 'F';
    elf[4] = 1u; elf[5] = 1u; elf[6] = 1u;
    wr16le_h(elf + 16, 2u);       // ET_EXEC
    wr16le_h(elf + 18, 243u);     // EM_RISCV
    wr32le_h(elf + 20, 1u);
    wr32le_h(elf + 24, 0x80000100u); // KSEG0 entry
    wr32le_h(elf + 28, 52u);      // e_phoff
    wr16le_h(elf + 40, 52u);      // e_ehsize
    wr16le_h(elf + 42, 32u);      // e_phentsize
    wr16le_h(elf + 44, 1u);       // e_phnum

    // PT_LOAD: p_offset=128, p_vaddr=0x80000000, p_paddr=0x40000000, p_filesz=256, p_memsz=512
    wr32le_h(elf + 52, 1u);
    wr32le_h(elf + 56, 128u);
    wr32le_h(elf + 60, 0x80000000u);
    wr32le_h(elf + 64, 0x40000000u);
    wr32le_h(elf + 68, 256u);
    wr32le_h(elf + 72, 512u);
    wr32le_h(elf + 76, 7u);
    for (uint32_t i = 0u; i < 256u; i++)
        elf[128u + i] = (uint8_t)(i ^ 0xA5u);

    uint8_t ram[4096];
    memset(ram, 0xDD, sizeof(ram));
    elf_load_result_t res;
    assert(elf32_load(elf, sizeof(elf), 0x40000000u, 0x40001000u, &res, ram) == 0);
    assert(res.entry_phys == 0x40000100u);
    assert(res.kernel_phys_base == 0x40000000u);
    assert(res.kernel_phys_end == 0x40001000u);
    for (uint32_t i = 0u; i < 256u; i++)
        assert(ram[i] == (uint8_t)(i ^ 0xA5u));
    for (uint32_t i = 256u; i < 512u; i++)
        assert(ram[i] == 0u);

    // Out-of-bounds segment rejected
    wr32le_h(elf + 72, 8192u);
    assert(elf32_load(elf, sizeof(elf), 0x40000000u, 0x40001000u, &res, ram) < 0);
    printf("PASS: test_elf_loader\n");
}

static void test_spifs_and_flash_prot(void)
{
    memset(g_flash, 0xFF, FLASH_BYTES);
    // Preserve sentinel outside SPIFS region (G2_LDR_SETTINGS at 0xFC0000) and test adjacent preservation
    g_flash[0xFC0000u] = 0x42u;

    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0x480000u, 1024u) == 1);
    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0x900000u, 1024u) == 1);
    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0x000000u, 1024u) == 0); // Golden protected
    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0x8C0000u, 1024u) == 0); // Factory MAC protected
    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0x940000u, 1024u) == 0); // PTCF protected
    assert(spi_flash_is_slot_allowed(SYS_ID_G2, 0xFC0000u, 1024u) == 0); // Loader settings protected

    assert(spifs_format() == 0);
    static const char cfg_txt[] = "timeout=2\nautoboot=1\nkernel=/boot/vmunix\n";
    assert(spifs_write_file("/boot/boot.cfg", (const uint8_t *)cfg_txt, sizeof(cfg_txt) - 1u) == 0);

    uint8_t blob[9000];
    for (uint32_t i = 0u; i < sizeof(blob); i++)
        blob[i] = (uint8_t)((i * 7u) ^ 0x5Au);
    assert(spifs_write_file("/boot/vmunix", blob, sizeof(blob)) == 0);

    // Remount from simulated flash bytes (resetting sector cache first)
    spi_flash_region_reset_cache();
    uint8_t rd[9500];
    uint32_t rlen = 0u;
    assert(spifs_read_file("/boot/vmunix", rd, sizeof(rd), &rlen) == 0);
    assert(rlen == sizeof(blob));
    assert(memcmp(rd, blob, sizeof(blob)) == 0);

    spifs_dirent_t ents[8];
    uint32_t cnt = 0u;
    assert(spifs_list_dir("/boot", ents, 8u, &cnt) == 0);
    assert(cnt == 2u);
    assert(g_flash[0xFC0000u] == 0x42u);
    printf("PASS: test_spifs_and_flash_prot\n");
}

// Simulated peer responding to ARP, TFTP (blocks 1..3 with packet drop on first block #2), and tracking TX
static const uint8_t g_dev_mac[6]  = {0x02u, 0x50u, 0x56u, 0x00u, 0x02u, 0x01u};
static const uint8_t g_srv_mac[6]  = {0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0x01u};
static const uint32_t g_dev_ip     = 0xC0000214u; // 192.0.2.20
static const uint32_t g_srv_ip     = 0xC000020Au; // 192.0.2.10
static uint8_t  g_tftp_expect[1124];
static int      g_dropped_blk2_once = 0;
static int      g_got_icmp_reply    = 0;
static int      g_got_ctrl_reply    = 0;
static int      g_got_prot_reply    = 0;
static char     g_last_con_reply[256];

static int host_tx_hook(const uint8_t *frame, uint32_t len, void *ctx)
{
    (void)ctx;
    uint16_t et = rd16be_h(frame + 12);
    if (et == 0x0806u && len >= 42u && rd16be_h(frame + 20) == 1u) {
        // ARP request -> inject ARP reply from g_srv_ip
        uint32_t tpa = rd32be_h(frame + 38);
        if (tpa == g_srv_ip) {
            uint8_t rep[60];
            memset(rep, 0, sizeof(rep));
            memcpy(rep + 0, frame + 6, 6u);
            memcpy(rep + 6, g_srv_mac, 6u);
            wr16be_h(rep + 12, 0x0806u);
            wr16be_h(rep + 14, 1u);
            wr16be_h(rep + 16, 0x0800u);
            rep[18] = 6u; rep[19] = 4u;
            wr16be_h(rep + 20, 2u);
            memcpy(rep + 22, g_srv_mac, 6u);
            wr32be_h(rep + 28, g_srv_ip);
            memcpy(rep + 32, frame + 22, 6u);
            wr32be_h(rep + 38, g_dev_ip);
            net_boot_test_inject_rx(rep, 60u);
        }
        return 0;
    }

    if (et == 0x0800u && len >= 42u) {
        const uint8_t *ip = frame + 14;
        uint8_t proto = ip[9];
        const uint8_t *l4 = ip + 20;
        if (proto == 1u && l4[0] == 0u) {
            g_got_icmp_reply = 1;
            return 0;
        }
        if (proto == 17u) {
            uint16_t sport = rd16be_h(l4 + 0);
            uint16_t dport = rd16be_h(l4 + 2);
            const uint8_t *upay = l4 + 8;
            uint16_t ulen = (uint16_t)(rd16be_h(l4 + 4) - 8u);

            if (dport == 6969u && ulen >= 2u && rd16be_h(upay) == 1u) { // TFTP RRQ
                uint8_t dpkt[516];
                uint8_t fbuf[600];
                uint32_t flen = 0u;
                wr16be_h(dpkt, 3u);
                wr16be_h(dpkt + 2, 1u);
                memcpy(dpkt + 4, g_tftp_expect, 512u);
                build_host_udp_frame(fbuf, &flen, g_srv_mac, g_dev_mac, g_srv_ip, g_dev_ip,
                                     54321u, sport, dpkt, 516u);
                net_boot_test_inject_rx(fbuf, flen);
            } else if (dport == 54321u && ulen == 4u && rd16be_h(upay) == 4u) { // TFTP ACK
                uint16_t ack = rd16be_h(upay + 2);
                uint8_t dpkt[516];
                uint8_t fbuf[600];
                uint32_t flen = 0u;
                if (ack == 1u) {
                    if (!g_dropped_blk2_once) {
                        g_dropped_blk2_once = 1; // Drop block 2 first time to test retransmit of ACK #1
                        return 0;
                    }
                    wr16be_h(dpkt, 3u);
                    wr16be_h(dpkt + 2, 2u);
                    memcpy(dpkt + 4, g_tftp_expect + 512u, 512u);
                    build_host_udp_frame(fbuf, &flen, g_srv_mac, g_dev_mac, g_srv_ip, g_dev_ip,
                                         54321u, sport, dpkt, 516u);
                    net_boot_test_inject_rx(fbuf, flen);
                } else if (ack == 2u) {
                    wr16be_h(dpkt, 3u);
                    wr16be_h(dpkt + 2, 3u);
                    memcpy(dpkt + 4, g_tftp_expect + 1024u, 100u);
                    build_host_udp_frame(fbuf, &flen, g_srv_mac, g_dev_mac, g_srv_ip, g_dev_ip,
                                         54321u, sport, dpkt, 104u);
                    net_boot_test_inject_rx(fbuf, flen);
                }
            } else if (sport == NET_CTRL_UDP_PORT && ulen >= 16u && upay[0] == 'p' && upay[1] == 't') {
                uint8_t cmd = upay[2], st = upay[3];
                if (cmd == NET_CTRL_CMD_CONSOLE && st == 0u) {
                    uint32_t plen = ulen - 16u;
                    if (plen >= sizeof(g_last_con_reply))
                        plen = sizeof(g_last_con_reply) - 1u;
                    memcpy(g_last_con_reply, upay + 16u, plen);
                    g_last_con_reply[plen] = '\0';
                    g_got_ctrl_reply = 1;
                } else if (cmd == NET_CTRL_CMD_FLASH_BEG && st == 4u) {
                    g_got_prot_reply = 1;
                }
            }
        }
    }
    return 0;
}

static void host_con_cb(const char *cmd, char *reply, uint32_t cap, uint32_t *out_len)
{
    int n = snprintf(reply, cap, "echo:%s\n", cmd);
    *out_len = (n > 0) ? (uint32_t)n : 0u;
}

static void test_net_and_tftp(void)
{
    uint8_t stage[16384];
    net_boot_test_set_hooks(host_tx_hook, NULL, stage, sizeof(stage), g_flash, FLASH_BYTES);
    net_boot_test_set_time_ms(100u);

    panoboot_cfg_t cfg;
    boot_cfg_defaults(&cfg);
    strcpy(cfg.net_mode, "static");
    cfg.ip = g_dev_ip;
    cfg.mask = 0xFFFFFF00u;
    cfg.gw = 0xC0000201u;
    net_boot_init(g_dev_mac, &cfg, 0);
    net_boot_set_con_cb(host_con_cb, NULL);

    for (uint32_t i = 0u; i < sizeof(g_tftp_expect); i++)
        g_tftp_expect[i] = (uint8_t)((i * 13u) + 3u);

    uint8_t tftp_out[2048];
    uint32_t tftp_len = 0u;
    assert(net_tftp_get(g_srv_ip, 6969u, "vmunix", tftp_out, sizeof(tftp_out), &tftp_len) == 0);
    assert(tftp_len == sizeof(g_tftp_expect));
    assert(g_dropped_blk2_once == 1);
    assert(memcmp(tftp_out, g_tftp_expect, sizeof(g_tftp_expect)) == 0);

    // Inject UDP :5054 CONSOLE & protected FLASH_BEG checks
    uint8_t pkt[256];
    uint32_t plen = 0u;
    uint8_t con_msg[32];
    memset(con_msg, 0, sizeof(con_msg));
    con_msg[0] = 'P'; con_msg[1] = 'T'; con_msg[2] = NET_CTRL_CMD_CONSOLE;
    wr32le_h(con_msg + 4, 1u);
    memcpy(con_msg + 16, "info", 4u);
    build_host_udp_frame(pkt, &plen, g_srv_mac, g_dev_mac, g_srv_ip, g_dev_ip, 50000u, NET_CTRL_UDP_PORT, con_msg, 20u);
    net_boot_test_inject_rx(pkt, plen);
    net_boot_test_poll_once();
    assert(g_got_ctrl_reply == 1 && strcmp(g_last_con_reply, "echo:info\n") == 0);

    // Protected sector rejection over UDP :5054
    memset(con_msg, 0, sizeof(con_msg));
    con_msg[0] = 'P'; con_msg[1] = 'T'; con_msg[2] = NET_CTRL_CMD_FLASH_BEG;
    wr32le_h(con_msg + 4, 2u);
    wr32le_h(con_msg + 8, 0x000000u); // G2 golden slot forbidden
    wr32le_h(con_msg + 12, 1024u);
    build_host_udp_frame(pkt, &plen, g_srv_mac, g_dev_mac, g_srv_ip, g_dev_ip, 50000u, NET_CTRL_UDP_PORT, con_msg, 16u);
    net_boot_test_inject_rx(pkt, plen);
    net_boot_test_poll_once();
    assert(g_got_prot_reply == 1);

    // ICMP Echo
    uint8_t icmp[64];
    memset(icmp, 0, sizeof(icmp));
    memcpy(icmp + 0, g_dev_mac, 6u);
    memcpy(icmp + 6, g_srv_mac, 6u);
    wr16be_h(icmp + 12, 0x0800u);
    icmp[14] = 0x45u;
    wr16be_h(icmp + 16, 28u);
    icmp[22] = 64u; icmp[23] = 1u;
    wr32be_h(icmp + 26, g_srv_ip);
    wr32be_h(icmp + 30, g_dev_ip);
    wr16be_h(icmp + 24, h_ip_csum(icmp + 14, 20u));
    icmp[34] = 8u;
    wr16be_h(icmp + 36, h_ip_csum(icmp + 34, 8u));
    net_boot_test_inject_rx(icmp, 60u);
    net_boot_test_poll_once();
    assert(g_got_icmp_reply == 1);

    printf("PASS: test_net_and_tftp\n");
}

static void test_usb_kbd(void)
{
    uint8_t last_keys[6];
    uint8_t rpt[8];
    char ch = 0;

    usb_kbd_reset_state();
    memset(last_keys, 0, sizeof(last_keys));

    // Normal 'a' press + held repeat suppression
    memset(rpt, 0, sizeof(rpt));
    rpt[2] = 0x04u; // 'a'
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 'a');
    assert(usb_kbd_getc_nb(&ch) == 0);

    // Release all
    memset(rpt, 0, sizeof(rpt));
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 0);

    // Shifted symbols: Shift+'1' -> '!', Shift+'a' -> 'A'
    memset(rpt, 0, sizeof(rpt));
    rpt[0] = 0x02u; // LSHIFT
    rpt[2] = 0x1Eu; // '1'
    rpt[3] = 0x04u; // 'a'
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == '!');
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 'A');
    assert(usb_kbd_getc_nb(&ch) == 0);

    // Caps Lock toggle: 'b' -> 'B', Shift+'b' -> 'b', toggle off -> 'b'
    memset(rpt, 0, sizeof(rpt));
    rpt[2] = 0x39u; // Caps Lock
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    rpt[2] = 0x05u; // 'b'
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 'B');

    memset(last_keys, 0, sizeof(last_keys));
    memset(rpt, 0, sizeof(rpt));
    rpt[0] = 0x20u; // RSHIFT
    rpt[2] = 0x05u;
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 'b');

    memset(rpt, 0, sizeof(rpt));
    rpt[2] = 0x39u; // Caps Lock off
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    rpt[2] = 0x05u; // 'b'
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 'b');

    // Ctrl-C, Backspace, Keypad '5' & Enter, Enter
    memset(rpt, 0, sizeof(rpt));
    rpt[0] = 0x01u; rpt[2] = 0x06u; // Ctrl-C
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    memset(rpt, 0, sizeof(rpt));
    rpt[2] = 0x2Au; // Backspace
    rpt[3] = 0x5Du; // KP '5'
    rpt[4] = 0x58u; // KP Enter
    rpt[5] = 0x28u; // Enter
    usb_kbd_decode_boot_report(last_keys, rpt, sizeof(rpt));
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == 0x03);
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == '\b');
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == '5');
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == '\r');
    assert(usb_kbd_getc_nb(&ch) == 1 && ch == '\r');
    assert(usb_kbd_getc_nb(&ch) == 0);

    printf("PASS: test_usb_kbd\n");
}

static int host_usb_read_cb(uint32_t lba, uint32_t count, void *buf, void *ctx)
{
    (void)ctx;
    return usb_msc_read_sectors(lba, count, buf);
}

static uint8_t *slurp_file(const char *path, uint32_t *out_len)
{
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    assert(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    assert(sz > 0);
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    *out_len = (uint32_t)sz;
    return buf;
}

static void verify_ffs_contents(const ffs_ro_t *fs, const uint8_t *rc_ref, uint32_t rc_len,
                                const uint8_t *init_ref, uint32_t init_len)
{
    ffs_dirent_t ents[32];
    uint32_t cnt = 0u;
    assert(ffs_ro_list_dir(fs, "/", ents, 32u, &cnt) == 0);
    int saw_sbin = 0, saw_etc = 0;
    for (uint32_t i = 0u; i < cnt; i++) {
        if (strcmp(ents[i].name, "sbin") == 0 && ents[i].is_dir) saw_sbin = 1;
        if (strcmp(ents[i].name, "etc") == 0 && ents[i].is_dir)  saw_etc = 1;
    }
    assert(saw_sbin && saw_etc);

    uint8_t *tmp = (uint8_t *)malloc(262144u);
    assert(tmp != NULL);
    uint32_t got = 0u;

    assert(ffs_ro_read_file(fs, "/etc/rc", tmp, 262144u, &got) == 0);
    assert(got == rc_len);
    assert(memcmp(tmp, rc_ref, rc_len) == 0);

    // /sbin/init (~86 KB) spans direct + single-indirect FFS blocks
    assert(ffs_ro_read_file(fs, "/sbin/init", tmp, 262144u, &got) == 0);
    assert(got == init_len);
    assert(memcmp(tmp, init_ref, init_len) == 0);

    assert(ffs_ro_read_file(fs, "/no/such/file", tmp, 262144u, &got) < 0);
    free(tmp);
}

static void test_ffs_ro(void)
{
    uint32_t rd_len = 0u, rc_len = 0u, init_len = 0u;
    uint8_t *rd_buf   = slurp_file("build/ramdisk.fs", &rd_len);
    uint8_t *rc_ref   = slurp_file("userland/etc/rc", &rc_len);
    uint8_t *init_ref = slurp_file("build/rootfs/sbin/init", &init_len);

    // 1) Raw FFS partition (no MBR)
    usb_msc_set_host_image(rd_buf, rd_len / 512u);
    ffs_ro_t fs;
    assert(ffs_ro_mount(&fs, host_usb_read_cb, NULL) == 0);
    assert(fs.part_lba == 0u);
    verify_ffs_contents(&fs, rc_ref, rc_len, init_ref, init_len);

    // 2) MBR with partition 0 type 0xB7 at LBA 2048
    uint32_t align = 2048u;
    uint32_t mbr_secs = align + (rd_len / 512u);
    uint8_t *mbr_img = (uint8_t *)calloc(mbr_secs, 512u);
    assert(mbr_img != NULL);
    mbr_img[446 + 4] = 0xB7u;
    wr32le_h(mbr_img + 446 + 8, align);
    wr32le_h(mbr_img + 446 + 12, rd_len / 512u);
    mbr_img[510] = 0x55u;
    mbr_img[511] = 0xAAu;
    memcpy(mbr_img + (size_t)align * 512u, rd_buf, rd_len);

    usb_msc_set_host_image(mbr_img, mbr_secs);
    assert(ffs_ro_mount(&fs, host_usb_read_cb, NULL) == 0);
    assert(fs.part_lba == align);
    verify_ffs_contents(&fs, rc_ref, rc_len, init_ref, init_len);

    free(mbr_img);
    free(init_ref);
    free(rc_ref);
    free(rd_buf);
    printf("PASS: test_ffs_ro\n");
}

static void test_g1_ptcf_pbcg(void)
{
    g_host_is_g2 = 0;
    memset(g_flash, 0xFF, sizeof(g_flash));
    g_spi_sr = 0x1Cu;
    g_spi_wren = 0;

    uint32_t rdid = spi_flash_rdid();
    assert(rdid == 0x202014u);
    assert(spi_flash_detect_bytes(rdid) == G1_FLASH_BYTES);

    // 1) Write PTCF bytes at 0x0F0000 and verify PBCG read returns missing
    const uint8_t ptcf_blob[32] = {
        0x50, 0x54, 0x43, 0x46, 0x01, 0x00, 0x00, 0x00,
        0x00, 0x1c, 0x23, 0xca, 0xfe, 0x01, 0x11, 0x22,
        0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa,
        0xbb, 0xcc, 0xdd, 0xee, 0xff, 0x00, 0x12, 0x34
    };
    assert(spi_flash_ptcf_write_sync(ptcf_blob, (uint32_t)sizeof(ptcf_blob)) == 0);
    char cfg_out[256];
    uint32_t out_len = 0u;
    assert(spi_flash_bootcfg_read(cfg_out, sizeof(cfg_out), &out_len) < 0);

    // 2) Write PBCG block at 0x0F1000; 64 KB RMW must preserve PTCF at 0x0F0000
    const char *cfg1 = "boot_source=usb\nusb_kernel=/vmunix\nbootargs=console=fb0 root=sd0a\n";
    assert(spi_flash_bootcfg_write(cfg1, (uint32_t)strlen(cfg1)) == 0);
    assert(spi_flash_bootcfg_read(cfg_out, sizeof(cfg_out), &out_len) == 0);
    assert(out_len == (uint32_t)strlen(cfg1));
    assert(strcmp(cfg_out, cfg1) == 0);
    uint8_t ptcf_rb[32];
    assert(spi_flash_ptcf_read_raw(ptcf_rb, (uint32_t)sizeof(ptcf_rb)) == 0);
    assert(memcmp(ptcf_rb, ptcf_blob, sizeof(ptcf_blob)) == 0);

    // 3) Rewrite PTCF via 64 KB RMW; must preserve PBCG at 0x0F1000
    uint8_t ptcf_blob2[32];
    memcpy(ptcf_blob2, ptcf_blob, sizeof(ptcf_blob2));
    ptcf_blob2[13] = 0x99u;
    assert(spi_flash_ptcf_write_sync(ptcf_blob2, (uint32_t)sizeof(ptcf_blob2)) == 0);
    assert(spi_flash_bootcfg_read(cfg_out, sizeof(cfg_out), &out_len) == 0);
    assert(strcmp(cfg_out, cfg1) == 0);
    assert(spi_flash_ptcf_read_raw(ptcf_rb, (uint32_t)sizeof(ptcf_rb)) == 0);
    assert(memcmp(ptcf_rb, ptcf_blob2, sizeof(ptcf_blob2)) == 0);

    // 4) Flip a byte inside PBCG payload and confirm CRC-32 check rejects it
    g_flash[ptcf_flash_offset() + SPI_FLASH_BOOTCFG_OFFSET_IN_SEC + 20u] ^= 0x55u;
    assert(spi_flash_bootcfg_read(cfg_out, sizeof(cfg_out), &out_len) == -3);

    g_host_is_g2 = 1;
    printf("PASS: test_g1_ptcf_pbcg\n");
}

int main(void)
{
    test_boot_cfg();
    test_elf_loader();
    test_spifs_and_flash_prot();
    test_g1_ptcf_pbcg();
    test_net_and_tftp();
    test_usb_kbd();
    test_ffs_ro();
    printf("ALL PANOBOOT HOST TESTS PASS\n");
    return 0;
}
