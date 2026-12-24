// SPDX-License-Identifier: GPL-3.0-or-later
// Stage-2 PanoBoot Main, CLI, SPIFS/TFTP Kernel+Ramdisk Loader & Bootinfo Handoff

#include "panoboot.h"
#include "libc_min.h"
#include "elf_loader.h"
#include "boot_cfg.h"
#include "spi_flash.h"
#include "spifs.h"
#include "net_boot.h"
#include "fb_console.h"
#include "usb_kbd.h"
#include "usb_msc.h"
#include "ffs_ro.h"
#include "../rom/panovnc_regs.h"

static panoboot_cfg_t g_cfg;
static ffs_ro_t       g_usb_ffs;
static int            g_usb_ffs_mounted = 0;
static uint8_t        g_mac[6];
static uint8_t        g_edid_raw[128];
static int            g_edid_valid = 0;

static char          *g_cap_buf  = NULL;
static uint32_t       g_cap_max  = 0u;
static uint32_t      *g_cap_len  = NULL;

static int            g_pending_boot   = 0;
static char           g_pending_src[16];
static int            g_pending_reboot = 0;
static char           g_dmesg_tmp[PANOBSD_MSGBUF_BSIZE + 1u];

static uint32_t extract_warm_msgbuf(char *out, uint32_t cap)
{
    const volatile panobsd_msgbuf_raw_t *mb =
        (const volatile panobsd_msgbuf_raw_t *)(uintptr_t)PANOBSD_MSGBUF_UNCACHED;
    if (!out || cap == 0u)
        return 0u;
    if (mb->msg_magic != PANOBSD_MSGBUF_MAGIC || mb->msg_bufx >= PANOBSD_MSGBUF_BSIZE)
        return 0u;

    uint32_t out_n = 0u;
    uint32_t wr = mb->msg_bufx;
    for (uint32_t i = 0u; i < PANOBSD_MSGBUF_BSIZE && (out_n + 1u) < cap; i++) {
        uint32_t idx = (wr + i) % PANOBSD_MSGBUF_BSIZE;
        char c = mb->msg_bufc[idx];
        if (c == '\n' || c == '\t' || (c >= 0x20 && c <= 0x7E))
            out[out_n++] = c;
    }
    out[out_n] = '\0';
    return out_n;
}

static void dump_warm_dmesg(uint32_t max_bytes)
{
    const volatile panobsd_warmboot_t *wb =
        (const volatile panobsd_warmboot_t *)(uintptr_t)PANOBSD_WARMBOOT_UNCACHED;
    if (wb->magic == PANOBSD_WARMBOOT_MAGIC) {
        char pmsg[192];
        uint32_t i = 0u;
        for (; i < sizeof(pmsg) - 1u && wb->panic_msg[i] != '\0'; i++)
            pmsg[i] = wb->panic_msg[i];
        pmsg[i] = '\0';
        if (wb->flags & PANOBSD_WARM_F_PANIC)
            panoboot_printf("Warm reset: PANIC (uptime %us) %s\n",
                            (unsigned)wb->uptime_sec, pmsg);
        else
            panoboot_printf("Warm reset: reboot (uptime %us howto=0x%x)\n",
                            (unsigned)wb->uptime_sec, (unsigned)wb->howto);
    }

    uint32_t n = extract_warm_msgbuf(g_dmesg_tmp, sizeof(g_dmesg_tmp));
    if (n == 0u) {
        panoboot_puts("(no kernel dmesg in RAM)\n");
        return;
    }

    uint32_t start = 0u;
    if (max_bytes > 0u && n > max_bytes) {
        start = n - max_bytes;
        while (start < n && g_dmesg_tmp[start] != '\n')
            start++;
        if (start < n && g_dmesg_tmp[start] == '\n')
            start++;
        if (start >= n)
            start = n - max_bytes;
    }
    panoboot_puts(g_dmesg_tmp + start);
    if (n > start && g_dmesg_tmp[n - 1u] != '\n')
        panoboot_putc('\n');
}

static void uart_putc_hw(char c)
{
    while (REG_UART_STATUS & UART_TX_FULL)
        ;
    REG_UART_DATA = (uint32_t)(uint8_t)c;
}

static int uart_getc_nb(char *out)
{
    if (REG_UART_STATUS & UART_RX_EMPTY)
        return 0;
    *out = (char)(REG_UART_DATA & 0xFFu);
    return 1;
}

static int console_getc_nb(char *out)
{
    if (uart_getc_nb(out))
        return 1;
    return usb_kbd_getc_nb(out);
}

void panoboot_putc(char c)
{
    if (c == '\n')
        uart_putc_hw('\r');
    uart_putc_hw(c);
    fb_console_putc(c);
    if (g_cap_buf && g_cap_len && (*g_cap_len + 1u) < g_cap_max) {
        g_cap_buf[*g_cap_len] = c;
        (*g_cap_len)++;
        g_cap_buf[*g_cap_len] = '\0';
    }
}

void panoboot_puts(const char *s)
{
    while (*s)
        panoboot_putc(*s++);
}

void panoboot_printf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    panoboot_puts(buf);
}

void panoboot_set_capture(char *buf, uint32_t cap, uint32_t *out_len)
{
    g_cap_buf = buf;
    g_cap_max = cap;
    g_cap_len = out_len;
    if (buf && cap > 0u)
        buf[0] = '\0';
    if (out_len)
        *out_len = 0u;
}

static void load_mac(uint8_t mac[6])
{
    const volatile boot_info_t *bi = (const volatile boot_info_t *)(uintptr_t)BOOT_INFO_UNCACHED;
    if (bi->magic == BOOT_INFO_MAGIC && bi->version == BOOT_INFO_VERSION) {
        for (int i = 0; i < 6; i++)
            mac[i] = bi->mac[i];
        return;
    }
    mac[0] = 0x02u; mac[1] = 0x50u; mac[2] = 0x56u;
    mac[3] = 0x00u; mac[4] = 0x02u; mac[5] = 0x01u;
}

static void load_config_from_flash_or_spifs(void)
{
    boot_cfg_defaults(&g_cfg);
    char text[1024];
    uint32_t len = 0u;
    if (BOARD_IS_G2()) {
        if (!spifs_is_mounted())
            return;
        if (spifs_read_file("/boot/boot.cfg", (uint8_t *)text, sizeof(text) - 1u, &len) == 0) {
            text[len] = '\0';
            (void)boot_cfg_parse(&g_cfg, text, len);
        }
    } else {
        if (spi_flash_bootcfg_read(text, sizeof(text), &len) == 0)
            (void)boot_cfg_parse(&g_cfg, text, len);
    }
}

static int usb_ffs_read_cb(uint32_t lba, uint32_t count, void *buf, void *ctx)
{
    (void)ctx;
    return usb_msc_read_sectors(lba, count, buf);
}

static int usb_try_mount(int force_rescan)
{
    usb_kbd_init();
    if (force_rescan || !usb_msc_is_ready()) {
        if (force_rescan) {
            g_usb_ffs_mounted = 0;
            (void)usb_msc_rescan();
        } else if (usb_msc_probe() != 0) {
            (void)usb_msc_rescan();
        }
    }
    if (!usb_msc_is_ready()) {
        g_usb_ffs_mounted = 0;
        return -1;
    }
    if (!g_usb_ffs_mounted) {
        if (ffs_ro_mount(&g_usb_ffs, usb_ffs_read_cb, NULL) != 0)
            return -2;
        g_usb_ffs_mounted = 1;
    }
    return 0;
}

static void load_usb_boot_cfg_override(void)
{
    if (!g_usb_ffs_mounted)
        return;
    char text[1024];
    uint32_t len = 0u;
    if (ffs_ro_read_file(&g_usb_ffs, "/boot.cfg", (uint8_t *)text, sizeof(text) - 1u, &len) == 0) {
        text[len] = '\0';
        (void)boot_cfg_parse(&g_cfg, text, len);
        panoboot_puts("USB /boot.cfg override loaded\n");
    }
}

static int save_config_to_flash_or_spifs(void)
{
    char text[1024];
    uint32_t len = 0u;
    if (boot_cfg_serialize(&g_cfg, text, sizeof(text), &len) != 0)
        return -1;
    if (BOARD_IS_G2())
        return spifs_write_file("/boot/boot.cfg", (const uint8_t *)text, len);
    return spi_flash_bootcfg_write(text, len);
}

static void apply_static_or_dhcp_wait(uint32_t wait_ms)
{
    if (net_boot_is_ready())
        return;
    uint32_t t0 = net_boot_now_ms();
    while (!net_boot_is_ready() && (uint32_t)(net_boot_now_ms() - t0) < wait_ms)
        net_boot_poll();
}

static int split_tokens(char *line, char *argv[], int max_args)
{
    int argc = 0;
    char *p = line;
    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            *p++ = '\0';
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            p++;
        if (*p)
            *p++ = '\0';
    }
    return argc;
}

static int bootargs_has_nfs_root(const char *s)
{
    if (!s)
        return 0;
    const char *p = s;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            p++;
        if (strncmp(p, "root=nfs", 8) == 0 &&
            (p[8] == '\0' || p[8] == ' ' || p[8] == '\t'))
            return 1;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    return 0;
}

static int execute_boot(const char *src_override, uint32_t tftp_srv_override, uint16_t tftp_port_override)
{
    const char *src = (src_override && src_override[0]) ? src_override : g_cfg.boot_source;
    int use_tftp = (strcmp(src, "tftp") == 0);
    int use_usb  = (strcmp(src, "usb") == 0);

    uint8_t  *stage = (uint8_t *)(uintptr_t)PANOBOOT_STAGE_ADDR;
    uint32_t  ksize = 0u;
    uint32_t  rd_sz = 0u;
    uint32_t  srv_ip = tftp_srv_override ? tftp_srv_override : g_cfg.tftp_server;
    uint16_t  port   = tftp_port_override ? tftp_port_override : g_cfg.tftp_port;
    const char *kname = use_tftp ? g_cfg.tftp_kernel :
                        (use_usb ? (g_cfg.usb_kernel[0] ? g_cfg.usb_kernel : "/vmunix") : g_cfg.kernel);

    if (use_usb) {
        if (usb_try_mount(0) != 0)
            (void)usb_try_mount(1);
        if (!g_usb_ffs_mounted) {
            if (!BOARD_IS_G2()) {
                panoboot_puts("No USB drive detected; dropping to panoboot> prompt\n");
                return -1;
            }
            panoboot_puts("USB boot failed (no USB disk/FFSv1), falling back to spifs\n");
            use_usb = 0;
            kname = g_cfg.kernel;
        } else {
            panoboot_printf("Loading kernel usb:%s\n", kname);
            int rc = ffs_ro_read_file(&g_usb_ffs, kname, stage, PANOBOOT_STAGE_MAX, &ksize);
            if (rc != 0) {
                if (!BOARD_IS_G2()) {
                    panoboot_printf("USB kernel error %d (%s); dropping to panoboot> prompt\n", rc, kname);
                    return -1;
                }
                panoboot_printf("USB kernel error %d (%s), falling back to spifs\n", rc, kname);
                use_usb = 0;
                kname = g_cfg.kernel;
            } else if (g_cfg.usb_ramdisk[0] && strcmp(g_cfg.usb_ramdisk, "none") != 0) {
                uint8_t *rd_dst = (uint8_t *)(uintptr_t)PANOBOOT_RAMDISK_ADDR;
                if (ffs_ro_read_file(&g_usb_ffs, g_cfg.usb_ramdisk, rd_dst, PANOBOOT_RAMDISK_MAX, &rd_sz) != 0)
                    rd_sz = 0u;
            }
        }
    }

    if (use_tftp) {
        apply_static_or_dhcp_wait(3000u);
        if (srv_ip == 0u)
            srv_ip = net_boot_get_dhcp_siaddr();
        char sip[20];
        pb_fmt_ipv4(srv_ip, sip, sizeof(sip));
        panoboot_printf("Loading kernel tftp://%s:%u/%s\n", sip, (unsigned)port, kname);
        int rc = net_tftp_get(srv_ip, port, kname, stage, PANOBOOT_STAGE_MAX, &ksize);
        if (rc != 0) {
            panoboot_printf("TFTP kernel error %d\n", rc);
            return -1;
        }
        if (g_cfg.tftp_ramdisk[0] && strcmp(g_cfg.tftp_ramdisk, "none") != 0) {
            uint8_t *rd_dst = (uint8_t *)(uintptr_t)PANOBOOT_RAMDISK_ADDR;
            if (net_tftp_get(srv_ip, port, g_cfg.tftp_ramdisk, rd_dst, PANOBOOT_RAMDISK_MAX, &rd_sz) != 0)
                rd_sz = 0u;
        }
    } else if (!use_usb) {
        panoboot_printf("Loading kernel spifs:%s\n", kname);
        int rc = spifs_read_file(kname, stage, PANOBOOT_STAGE_MAX, &ksize);
        if (rc != 0) {
            panoboot_printf("SPIFS kernel error %d (%s)\n", rc, kname);
            return -1;
        }
        if (g_cfg.ramdisk[0] && strcmp(g_cfg.ramdisk, "none") != 0) {
            uint8_t *rd_dst = (uint8_t *)(uintptr_t)PANOBOOT_RAMDISK_ADDR;
            if (spifs_read_file(g_cfg.ramdisk, rd_dst, PANOBOOT_RAMDISK_MAX, &rd_sz) != 0)
                rd_sz = 0u;
        }
    }

    elf_load_result_t el;
    int erc = elf32_load(stage, ksize, PANOBOOT_KERNEL_BASE, PANOBOOT_KERNEL_LIMIT, &el, NULL);
    if (erc != 0) {
        panoboot_printf("ELF load failed (%d)\n", erc);
        return -2;
    }

    if (bootargs_has_nfs_root(g_cfg.bootargs) && !net_boot_is_ready())
        apply_static_or_dhcp_wait(5000u);

    volatile panobsd_bootinfo_t *bi = (volatile panobsd_bootinfo_t *)(uintptr_t)PANOBSD_BOOTINFO_ADDR;
    memset((void *)bi, 0, sizeof(*bi));
    bi->magic            = PANOBSD_BOOTINFO_MAGIC;
    bi->version          = PANOBSD_BOOTINFO_VERSION;
    bi->size             = (uint32_t)sizeof(panobsd_bootinfo_t);
    bi->sys_id           = REG_SYS_ID;
    bi->mem_base         = DRAM_CACHED_BASE;
    bi->mem_size         = PANOBOOT_MEM_SIZE;
    bi->kernel_phys_base = el.kernel_phys_base;
    bi->kernel_phys_end  = el.kernel_phys_end;
    bi->ramdisk_phys     = rd_sz ? PANOBOOT_RAMDISK_ADDR : 0u;
    bi->ramdisk_size     = rd_sz;
    bi->fb_phys          = PANOBOOT_FB_PHYS;
    bi->fb_width         = 640u;
    bi->fb_height        = 480u;
    bi->fb_pitch         = 640u;
    bi->fb_bpp           = 8u;
    bi->net_valid        = net_boot_is_ready() ? 1u : 0u;
    for (int i = 0; i < 6; i++)
        bi->mac[i] = g_mac[i];
    bi->net_dhcp    = (strcmp(g_cfg.net_mode, "dhcp") == 0) ? 1u : 0u;
    bi->ip_addr     = net_boot_get_ip();
    bi->netmask     = net_boot_get_mask();
    bi->gateway     = net_boot_get_gw();
    bi->dns_addr    = net_boot_get_dns();
    bi->tftp_server = srv_ip;
    bi->gw_version  = REG_GW_VERSION;
    bi->gw_git_rev  = REG_GW_GIT_REV;
    bi->edid_valid  = (uint8_t)(g_edid_valid ? 1u : 0u);
    if (g_edid_valid) {
        for (int i = 0; i < 128; i++)
            bi->edid_raw[i] = g_edid_raw[i];
    }
    strncpy((char *)bi->bootfile, kname, sizeof(bi->bootfile) - 1u);
    strncpy((char *)bi->bootargs, g_cfg.bootargs, sizeof(bi->bootargs) - 1u);
    bi->crc32 = pb_crc32((const void *)bi, (uint32_t)(sizeof(panobsd_bootinfo_t) - 4u));

    panoboot_printf("Booting entry=0x%08x rd=0x%08x (%u B)\n",
                    (unsigned)el.entry_phys, (unsigned)bi->ramdisk_phys, (unsigned)rd_sz);
    while (!(REG_UART_STATUS & UART_TX_EMPTY))
        ;

    panoboot_jump_kernel(el.entry_phys, PANOBSD_BOOTINFO_ADDR, PANOBSD_BOOTINFO_MAGIC);
    return 0;
}

static void cmd_ls(const char *path)
{
    spifs_dirent_t ents[24];
    uint32_t cnt = 0u;
    const char *p = (path && path[0]) ? path : "/boot";
    if (spifs_list_dir(p, ents, 24u, &cnt) != 0) {
        panoboot_printf("ls: cannot open %s\n", p);
        return;
    }
    for (uint32_t i = 0u; i < cnt && i < 24u; i++) {
        panoboot_printf("%s %8u %s\n", ents[i].is_dir ? "DIR " : "FILE",
                        (unsigned)ents[i].size, ents[i].name);
    }
}

static void cmd_cat(const char *path)
{
    if (!path || !path[0]) {
        panoboot_puts("usage: cat <path>\n");
        return;
    }
    char buf[768];
    uint32_t n = 0u;
    if (spifs_read_file(path, (uint8_t *)buf, sizeof(buf) - 1u, &n) != 0) {
        panoboot_printf("cat: cannot read %s\n", path);
        return;
    }
    buf[n] = '\0';
    panoboot_puts(buf);
    if (n > 0u && buf[n - 1u] != '\n')
        panoboot_putc('\n');
}

static void cmd_usb(int argc, char *argv[])
{
    if (argc >= 2 && strcmp(argv[1], "rescan") == 0) {
        int rc = usb_try_mount(1);
        if (!usb_msc_is_ready()) {
            panoboot_puts("usb rescan: no disk found\n");
            return;
        }
        panoboot_printf("usb0: %s %s (%u MB, %u secs) ffs=%d\n",
                        usb_msc_vendor(), usb_msc_product(),
                        (unsigned)(usb_msc_total_sectors() / 2048u),
                        (unsigned)usb_msc_total_sectors(),
                        (rc == 0 && g_usb_ffs_mounted) ? 1 : 0);
        return;
    }
    if (argc >= 2 && strcmp(argv[1], "ls") == 0) {
        if (usb_try_mount(0) != 0) {
            panoboot_puts("usb ls: USB FFS not mounted\n");
            return;
        }
        ffs_dirent_t ents[24];
        uint32_t cnt = 0u;
        const char *p = (argc >= 3 && argv[2][0]) ? argv[2] : "/";
        if (ffs_ro_list_dir(&g_usb_ffs, p, ents, 24u, &cnt) != 0) {
            panoboot_printf("usb ls: cannot open %s\n", p);
            return;
        }
        for (uint32_t i = 0u; i < cnt && i < 24u; i++) {
            panoboot_printf("%s %8u %s\n", ents[i].is_dir ? "DIR " : "FILE",
                            (unsigned)ents[i].size, ents[i].name);
        }
        return;
    }
    if (argc >= 2 && strcmp(argv[1], "cat") == 0) {
        if (argc < 3 || !argv[2][0]) {
            panoboot_puts("usage: usb cat <path>\n");
            return;
        }
        if (usb_try_mount(0) != 0) {
            panoboot_puts("usb cat: USB FFS not mounted\n");
            return;
        }
        char buf[768];
        uint32_t n = 0u;
        if (ffs_ro_read_file(&g_usb_ffs, argv[2], (uint8_t *)buf, sizeof(buf) - 1u, &n) != 0) {
            panoboot_printf("usb cat: cannot read %s\n", argv[2]);
            return;
        }
        buf[n] = '\0';
        panoboot_puts(buf);
        if (n > 0u && buf[n - 1u] != '\n')
            panoboot_putc('\n');
        return;
    }

    (void)usb_try_mount(0);
    if (!usb_msc_is_ready()) {
        panoboot_puts("usb0: not present\n");
        return;
    }
    panoboot_printf("usb0: %s %s (%u MB, %u secs) ffs=%d part_lba=%u\n",
                    usb_msc_vendor(), usb_msc_product(),
                    (unsigned)(usb_msc_total_sectors() / 2048u),
                    (unsigned)usb_msc_total_sectors(),
                    g_usb_ffs_mounted,
                    (unsigned)(g_usb_ffs_mounted ? g_usb_ffs.part_lba : 0u));
}

static void parse_ip_port(const char *arg, uint32_t *ip_out, uint16_t *port_out)
{
    char tmp[32];
    strncpy(tmp, arg, sizeof(tmp) - 1u);
    tmp[sizeof(tmp) - 1u] = '\0';
    char *col = strchr(tmp, ':');
    if (col) {
        *col = '\0';
        *port_out = (uint16_t)strtoul(col + 1, NULL, 10);
    } else {
        *port_out = g_cfg.tftp_port ? g_cfg.tftp_port : 69u;
    }
    (void)pb_parse_ipv4(tmp, ip_out);
}

void panoboot_run_cmd(const char *line_in)
{
    char line[256];
    strncpy(line, line_in ? line_in : "", sizeof(line) - 1u);
    line[sizeof(line) - 1u] = '\0';

    char *argv[12];
    int argc = split_tokens(line, argv, 12);
    if (argc == 0)
        return;

    if (strcmp(argv[0], "help") == 0 || strcmp(argv[0], "?") == 0) {
        panoboot_puts(
            "Commands: help info dmesg [all|clear] ls [dir] cat <file> rm <file> format\n"
            "          usb [rescan|ls [dir]|cat <file>]\n"
            "          set [k v] save net [dhcp|static ip mask gw] tftp <ip[:port]> <file> [spifs_dst]\n"
            "          boot [spifs|tftp|usb] reboot\n");
    } else if (strcmp(argv[0], "dmesg") == 0) {
        if (argc >= 2 && strcmp(argv[1], "clear") == 0) {
            volatile panobsd_warmboot_t *wb =
                (volatile panobsd_warmboot_t *)(uintptr_t)PANOBSD_WARMBOOT_UNCACHED;
            volatile panobsd_msgbuf_raw_t *mb =
                (volatile panobsd_msgbuf_raw_t *)(uintptr_t)PANOBSD_MSGBUF_UNCACHED;
            wb->magic = 0u;
            mb->msg_magic = 0u;
            panoboot_puts("dmesg cleared\n");
        } else if (argc >= 2 && strcmp(argv[1], "all") == 0) {
            dump_warm_dmesg(0u);
        } else {
            dump_warm_dmesg(g_cap_buf ? 860u : 1400u);
        }
    } else if (strcmp(argv[0], "info") == 0) {
        char sip[20], smask[20], sgw[20], stftp[20];
        uint32_t used = 0u, tot = 0u, bsz = 0u;
        uint16_t mbps = 0u;
        int link = net_boot_link_up(&mbps);
        (void)spifs_stat_fs(&used, &tot, &bsz);
        pb_fmt_ipv4(net_boot_get_ip(), sip, sizeof(sip));
        pb_fmt_ipv4(net_boot_get_mask(), smask, sizeof(smask));
        pb_fmt_ipv4(net_boot_get_gw(), sgw, sizeof(sgw));
        pb_fmt_ipv4(g_cfg.tftp_server, stftp, sizeof(stftp));
        panoboot_printf("PanoBoot M2 gw=%08x rdid=%06x spifs=%u/%u*%uB link=%d(%uM) kbd=%d usb=%d(%uMB)\n"
                        "ip=%s mask=%s gw=%s src=%s kernel=%s usb_kernel=%s usb_ramdisk=%s\n"
                        "tftp=%s:%u bootargs=\"%s\"\n",
                        (unsigned)REG_GW_VERSION, (unsigned)spi_flash_rdid(),
                        (unsigned)used, (unsigned)tot, (unsigned)bsz, link, (unsigned)mbps,
                        usb_kbd_count(), g_usb_ffs_mounted,
                        (unsigned)(usb_msc_is_ready() ? (usb_msc_total_sectors() / 2048u) : 0u),
                        sip, smask, sgw, g_cfg.boot_source, g_cfg.kernel,
                        g_cfg.usb_kernel, g_cfg.usb_ramdisk,
                        stftp, (unsigned)g_cfg.tftp_port, g_cfg.bootargs);
    } else if (strcmp(argv[0], "usb") == 0) {
        cmd_usb(argc, argv);
    } else if (strcmp(argv[0], "ls") == 0) {
        cmd_ls(argc >= 2 ? argv[1] : "/boot");
    } else if (strcmp(argv[0], "cat") == 0) {
        cmd_cat(argc >= 2 ? argv[1] : "");
    } else if (strcmp(argv[0], "rm") == 0 && argc >= 2) {
        int rc = spifs_remove(argv[1]);
        panoboot_printf("rm %s -> %d\n", argv[1], rc);
    } else if (strcmp(argv[0], "format") == 0) {
        int rc = spifs_format();
        if (rc == 0)
            rc = save_config_to_flash_or_spifs();
        panoboot_printf("format -> %d\n", rc);
    } else if (strcmp(argv[0], "set") == 0) {
        if (argc == 1) {
            char buf[768];
            uint32_t n = 0u;
            if (boot_cfg_serialize(&g_cfg, buf, sizeof(buf), &n) == 0)
                panoboot_puts(buf);
        } else if (argc >= 3) {
            // Reassemble argv[2..] with spaces for bootargs
            char val[192];
            val[0] = '\0';
            for (int i = 2; i < argc; i++) {
                size_t cur = strlen(val);
                snprintf(val + cur, sizeof(val) - cur, "%s%s", (i > 2) ? " " : "", argv[i]);
            }
            int rc = boot_cfg_set_kv(&g_cfg, argv[1], val);
            panoboot_printf("set %s -> %d\n", argv[1], rc);
        }
    } else if (strcmp(argv[0], "save") == 0) {
        panoboot_printf("save config -> %d\n", save_config_to_flash_or_spifs());
    } else if (strcmp(argv[0], "net") == 0) {
        if (argc >= 2 && strcmp(argv[1], "dhcp") == 0) {
            strcpy(g_cfg.net_mode, "dhcp");
            g_cfg.ip = 0u;
            net_boot_init(g_mac, &g_cfg, 100);
            panoboot_puts("net=dhcp\n");
        } else if (argc >= 3 && strcmp(argv[1], "static") == 0) {
            uint32_t ip = 0u, mk = 0xFFFFFF00u, gw = 0u;
            if (pb_parse_ipv4(argv[2], &ip) == 0) {
                if (argc >= 4) (void)pb_parse_ipv4(argv[3], &mk);
                if (argc >= 5) (void)pb_parse_ipv4(argv[4], &gw);
                strcpy(g_cfg.net_mode, "static");
                g_cfg.ip = ip; g_cfg.mask = mk; g_cfg.gw = gw;
                net_boot_init(g_mac, &g_cfg, 100);
                panoboot_puts("net=static ok\n");
            } else {
                panoboot_puts("bad ipv4\n");
            }
        } else {
            char sip[20];
            pb_fmt_ipv4(net_boot_get_ip(), sip, sizeof(sip));
            panoboot_printf("mac=%02x:%02x:%02x:%02x:%02x:%02x ip=%s\n",
                            g_mac[0], g_mac[1], g_mac[2], g_mac[3], g_mac[4], g_mac[5], sip);
        }
    } else if (strcmp(argv[0], "tftp") == 0 && argc >= 3) {
        uint32_t ip = 0u;
        uint16_t port = 69u;
        parse_ip_port(argv[1], &ip, &port);
        uint32_t sz = 0u;
        uint8_t *stage = (uint8_t *)(uintptr_t)PANOBOOT_STAGE_ADDR;
        int rc = net_tftp_get(ip, port, argv[2], stage, PANOBOOT_STAGE_MAX, &sz);
        if (rc != 0) {
            panoboot_printf("tftp err=%d\n", rc);
        } else if (argc >= 4) {
            int wrc = spifs_write_file(argv[3], stage, sz);
            panoboot_printf("tftp ok=%u B -> %s (%d)\n", (unsigned)sz, argv[3], wrc);
        } else {
            panoboot_printf("tftp ok=%u B crc=%08x\n", (unsigned)sz, (unsigned)pb_crc32(stage, sz));
        }
    } else if (strcmp(argv[0], "boot") == 0) {
        g_pending_boot = 1;
        strncpy(g_pending_src, (argc >= 2) ? argv[1] : g_cfg.boot_source, sizeof(g_pending_src) - 1u);
        g_pending_src[sizeof(g_pending_src) - 1u] = '\0';
        panoboot_printf("Scheduling boot %s\n", g_pending_src);
    } else if (strcmp(argv[0], "reboot") == 0) {
        g_pending_reboot = 1;
        panoboot_puts("Rebooting...\n");
    } else {
        panoboot_printf("Unknown command: %s\n", argv[0]);
    }
}

static void net_con_handler(const char *cmd, char *reply, uint32_t cap, uint32_t *out_len)
{
    panoboot_set_capture(reply, cap, out_len);
    panoboot_run_cmd(cmd);
    panoboot_set_capture(NULL, 0u, NULL);
}

static void net_con_post_handler(void)
{
    // Pump TX briefly so the UDP reply leaves eth_mac before jumping/resetting
    for (int i = 0; i < 4000; i++)
        net_boot_poll();
    if (g_pending_reboot) {
        g_pending_reboot = 0;
        (void)spifs_sync();
        REG_SOFT_RESET = SOFT_RESET_MAGIC;
        for (;;)
            ;
    }
    if (g_pending_boot) {
        g_pending_boot = 0;
        (void)execute_boot(g_pending_src, 0u, 0u);
    }
}

void panoboot_main(void)
{
    if (BOARD_IS_G2()) {
        REG_GPIO_OUT = GPIO_ETH_RST_N | GPIO_USB_RST_N | GPIO_UHUB_RST_N | LED_BLUE_BIT;
    } else {
        // On G1, keep USB/hub in reset until usb_kbd_init() runs CFG_SEL=00 strapping,
        // and pulse KSZ8721BL ETH_RST_N low for 10 ms before deasserting.
        REG_GPIO_OUT = LED_BLUE_BIT;
        uint32_t t_rst = REG_TIME_US_LO;
        while ((uint32_t)(REG_TIME_US_LO - t_rst) < 10000u)
            ;
        REG_GPIO_OUT = GPIO_ETH_RST_N | LED_BLUE_BIT;
        t_rst = REG_TIME_US_LO;
        while ((uint32_t)(REG_TIME_US_LO - t_rst) < 10000u)
            ;
    }
    panoboot_puts("\nPanoBSD Stage-2 Bootloader (panoboot M2)\n");
    load_mac(g_mac);
    fb_console_init();
    g_edid_valid = (fb_console_read_edid(g_edid_raw) == 0);

    (void)spi_flash_wakeup();
    if (BOARD_IS_G2()) {
        int frc = spifs_mount(1);
        panoboot_printf("SPIFS mount=%d rdid=%06x\n", frc, (unsigned)spi_flash_rdid());
    } else {
        panoboot_printf("Flash rdid=%06x (%s)\n",
                        (unsigned)spi_flash_rdid(), spi_flash_chip_name(spi_flash_rdid()));
    }
    load_config_from_flash_or_spifs();

    const volatile panobsd_warmboot_t *wb =
        (const volatile panobsd_warmboot_t *)(uintptr_t)PANOBSD_WARMBOOT_UNCACHED;
    const volatile panobsd_msgbuf_raw_t *mb =
        (const volatile panobsd_msgbuf_raw_t *)(uintptr_t)PANOBSD_MSGBUF_UNCACHED;
    int has_warm_log = (wb->magic == PANOBSD_WARMBOOT_MAGIC || mb->msg_magic == PANOBSD_MSGBUF_MAGIC);
    int warm_panic = (wb->magic == PANOBSD_WARMBOOT_MAGIC && (wb->flags & PANOBSD_WARM_F_PANIC) != 0u);

    // Skip blocking 2.5s PHY wait when immediate SPIFS/USB autoboot is requested (fast sim boot)
    int nfs_root = bootargs_has_nfs_root(g_cfg.bootargs);
    int fast_spifs = (!warm_panic && !nfs_root && g_cfg.autoboot && g_cfg.timeout == 0u && strcmp(g_cfg.boot_source, "spifs") == 0);
    int fast_usb   = (!warm_panic && !nfs_root && g_cfg.autoboot && g_cfg.timeout == 0u && strcmp(g_cfg.boot_source, "usb") == 0);
    int wait_ms    = (fast_spifs || fast_usb) ? 0 : 2500;
    if (!fast_spifs) {
        usb_kbd_init();
        if (usb_try_mount(0) == 0)
            load_usb_boot_cfg_override();
    }
    net_boot_init(g_mac, &g_cfg, wait_ms);
    net_boot_set_con_cb(net_con_handler, net_con_post_handler);

    if (has_warm_log) {
        panoboot_puts("--- Warm reset dmesg ---\n");
        dump_warm_dmesg(1100u);
        panoboot_puts("--- End warm reset dmesg ('dmesg all' for full log) ---\n");
    }

    if (warm_panic) {
        panoboot_puts("Autoboot paused after kernel panic (type 'boot' to restart).\n");
    } else if (g_cfg.autoboot) {
        if (g_cfg.timeout == 0u) {
            (void)execute_boot(NULL, 0u, 0u);
        } else {
            panoboot_printf("Autoboot %s in %us (press any key to stop): ",
                            g_cfg.boot_source, (unsigned)g_cfg.timeout);
            int interrupted = 0;
            uint32_t last_sec = g_cfg.timeout;
            uint32_t t0 = net_boot_now_ms();
            while ((uint32_t)(net_boot_now_ms() - t0) < (g_cfg.timeout * 1000u)) {
                net_boot_poll();
                usb_kbd_poll();
                char ch = 0;
                if (console_getc_nb(&ch)) {
                    interrupted = 1;
                    panoboot_puts("\n");
                    break;
                }
                if (g_pending_boot || g_pending_reboot) {
                    interrupted = 1;
                    break;
                }
                uint32_t rem = g_cfg.timeout - ((net_boot_now_ms() - t0) / 1000u);
                if (rem != last_sec) {
                    last_sec = rem;
                    panoboot_printf("%u ", (unsigned)rem);
                }
            }
            if (!interrupted) {
                panoboot_putc('\n');
                (void)execute_boot(NULL, 0u, 0u);
            }
        }
    }

    usb_kbd_init();
    panoboot_puts("panoboot> ");
    char line[192];
    uint32_t lpos = 0u;
    for (;;) {
        net_boot_poll();
        usb_kbd_poll();
        char ch = 0;
        if (console_getc_nb(&ch)) {
            if (ch == '\r' || ch == '\n') {
                panoboot_putc('\n');
                line[lpos] = '\0';
                panoboot_run_cmd(line);
                if (g_pending_boot) {
                    g_pending_boot = 0;
                    (void)execute_boot(g_pending_src, 0u, 0u);
                }
                if (g_pending_reboot) {
                    g_pending_reboot = 0;
                    (void)spifs_sync();
                    REG_SOFT_RESET = SOFT_RESET_MAGIC;
                }
                lpos = 0u;
                panoboot_puts("panoboot> ");
            } else if (ch == 0x03) {
                panoboot_puts("^C\npanoboot> ");
                lpos = 0u;
            } else if (ch == 0x15) {
                while (lpos > 0u) {
                    lpos--;
                    panoboot_puts("\b \b");
                }
            } else if ((ch == '\b' || ch == 0x7Fu)) {
                if (lpos > 0u) {
                    lpos--;
                    panoboot_puts("\b \b");
                }
            } else if (ch >= 0x20 && lpos + 1u < sizeof(line)) {
                line[lpos++] = ch;
                panoboot_putc(ch);
            }
        }
    }
}
