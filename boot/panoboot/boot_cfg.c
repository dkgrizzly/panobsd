// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot Persistent Boot Configuration Parser & Serializer

#include "boot_cfg.h"
#include "libc_min.h"

int pb_parse_ipv4(const char *s, uint32_t *ip_out)
{
    if (!s || !ip_out)
        return -1;
    uint32_t ip = 0u;
    for (int oct = 0; oct < 4; oct++) {
        if (*s < '0' || *s > '9')
            return -1;
        uint32_t v = 0u;
        while (*s >= '0' && *s <= '9') {
            v = v * 10u + (uint32_t)(*s - '0');
            if (v > 255u)
                return -1;
            s++;
        }
        ip = (ip << 8) | v;
        if (oct < 3) {
            if (*s != '.')
                return -1;
            s++;
        }
    }
    if (*s != '\0')
        return -1;
    *ip_out = ip;
    return 0;
}

void pb_fmt_ipv4(uint32_t ip, char *buf, uint32_t cap)
{
    snprintf(buf, cap, "%u.%u.%u.%u",
             (unsigned)((ip >> 24) & 0xFFu),
             (unsigned)((ip >> 16) & 0xFFu),
             (unsigned)((ip >> 8) & 0xFFu),
             (unsigned)(ip & 0xFFu));
}

static void copy_str_safe(char *dst, uint32_t cap, const char *src)
{
    if (!dst || cap == 0u)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, cap - 1u);
    dst[cap - 1u] = '\0';
}

void boot_cfg_defaults(panoboot_cfg_t *cfg)
{
    if (!cfg)
        return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->timeout     = 3u;
    cfg->autoboot    = 1u;
    cfg->tftp_port   = 69u;
    cfg->mask        = 0xFFFFFF00u;
#ifdef PANOBOOT_G1
    copy_str_safe(cfg->boot_source,  sizeof(cfg->boot_source),  "usb");
    copy_str_safe(cfg->kernel,       sizeof(cfg->kernel),       "/vmunix");
    copy_str_safe(cfg->ramdisk,      sizeof(cfg->ramdisk),      "none");
    copy_str_safe(cfg->bootargs,     sizeof(cfg->bootargs),     "console=fb0 root=sd0a");
#else
    copy_str_safe(cfg->boot_source,  sizeof(cfg->boot_source),  "spifs");
    copy_str_safe(cfg->kernel,       sizeof(cfg->kernel),       "/boot/vmunix");
    copy_str_safe(cfg->ramdisk,      sizeof(cfg->ramdisk),      "/boot/ramdisk.fs");
    copy_str_safe(cfg->bootargs,     sizeof(cfg->bootargs),     "console=uart0 root=md0");
#endif
    copy_str_safe(cfg->net_mode,     sizeof(cfg->net_mode),     "dhcp");
    copy_str_safe(cfg->tftp_kernel,  sizeof(cfg->tftp_kernel),  "vmunix");
    copy_str_safe(cfg->tftp_ramdisk, sizeof(cfg->tftp_ramdisk), "ramdisk.fs");
    copy_str_safe(cfg->usb_kernel,   sizeof(cfg->usb_kernel),   "/vmunix");
    copy_str_safe(cfg->usb_ramdisk,  sizeof(cfg->usb_ramdisk),  "none");
}

int boot_cfg_set_kv(panoboot_cfg_t *cfg, const char *key, const char *val)
{
    if (!cfg || !key || !val)
        return -1;

    if (strcmp(key, "timeout") == 0) {
        cfg->timeout = (uint32_t)strtoul(val, NULL, 10);
    } else if (strcmp(key, "autoboot") == 0) {
        cfg->autoboot = (uint8_t)((strtoul(val, NULL, 10) != 0ul) ? 1u : 0u);
    } else if (strcmp(key, "boot_source") == 0) {
        if (strcmp(val, "spifs") != 0 && strcmp(val, "tftp") != 0 && strcmp(val, "usb") != 0)
            return -2;
        copy_str_safe(cfg->boot_source, sizeof(cfg->boot_source), val);
    } else if (strcmp(key, "kernel") == 0) {
        copy_str_safe(cfg->kernel, sizeof(cfg->kernel), val);
    } else if (strcmp(key, "ramdisk") == 0) {
        copy_str_safe(cfg->ramdisk, sizeof(cfg->ramdisk), val);
    } else if (strcmp(key, "bootargs") == 0) {
        copy_str_safe(cfg->bootargs, sizeof(cfg->bootargs), val);
    } else if (strcmp(key, "net_mode") == 0) {
        if (strcmp(val, "dhcp") != 0 && strcmp(val, "static") != 0)
            return -2;
        copy_str_safe(cfg->net_mode, sizeof(cfg->net_mode), val);
    } else if (strcmp(key, "ip") == 0) {
        uint32_t ip = 0u;
        if (pb_parse_ipv4(val, &ip) != 0)
            return -2;
        cfg->ip = ip;
    } else if (strcmp(key, "mask") == 0) {
        uint32_t ip = 0u;
        if (pb_parse_ipv4(val, &ip) != 0)
            return -2;
        cfg->mask = ip;
    } else if (strcmp(key, "gw") == 0) {
        uint32_t ip = 0u;
        if (pb_parse_ipv4(val, &ip) != 0)
            return -2;
        cfg->gw = ip;
    } else if (strcmp(key, "dns") == 0) {
        uint32_t ip = 0u;
        if (pb_parse_ipv4(val, &ip) != 0)
            return -2;
        cfg->dns = ip;
    } else if (strcmp(key, "tftp_server") == 0) {
        uint32_t ip = 0u;
        if (pb_parse_ipv4(val, &ip) != 0)
            return -2;
        cfg->tftp_server = ip;
    } else if (strcmp(key, "tftp_port") == 0) {
        unsigned long p = strtoul(val, NULL, 10);
        if (p == 0ul || p > 65535ul)
            return -2;
        cfg->tftp_port = (uint16_t)p;
    } else if (strcmp(key, "tftp_kernel") == 0) {
        copy_str_safe(cfg->tftp_kernel, sizeof(cfg->tftp_kernel), val);
    } else if (strcmp(key, "tftp_ramdisk") == 0) {
        copy_str_safe(cfg->tftp_ramdisk, sizeof(cfg->tftp_ramdisk), val);
    } else if (strcmp(key, "usb_kernel") == 0) {
        copy_str_safe(cfg->usb_kernel, sizeof(cfg->usb_kernel), val);
    } else if (strcmp(key, "usb_ramdisk") == 0) {
        copy_str_safe(cfg->usb_ramdisk, sizeof(cfg->usb_ramdisk), val);
    } else {
        return -1;
    }
    return 0;
}

static char *trim_span(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n > 0u && (s[n - 1u] == ' ' || s[n - 1u] == '\t' || s[n - 1u] == '\r')) {
        s[n - 1u] = '\0';
        n--;
    }
    return s;
}

int boot_cfg_parse(panoboot_cfg_t *cfg, const char *text, uint32_t len)
{
    if (!cfg || !text)
        return -1;

    char line[320];
    uint32_t pos = 0u;
    while (pos < len) {
        uint32_t lpos = 0u;
        while (pos < len && text[pos] != '\n') {
            if (lpos + 1u < sizeof(line))
                line[lpos++] = text[pos];
            pos++;
        }
        if (pos < len && text[pos] == '\n')
            pos++;
        line[lpos] = '\0';

        char *p = trim_span(line);
        if (p[0] == '\0' || p[0] == '#')
            continue;
        char *eq = strchr(p, '=');
        if (!eq)
            continue;
        *eq = '\0';
        char *k = trim_span(p);
        char *v = trim_span(eq + 1);
        (void)boot_cfg_set_kv(cfg, k, v);
    }
    return 0;
}

int boot_cfg_serialize(const panoboot_cfg_t *cfg, char *out, uint32_t cap, uint32_t *out_len)
{
    if (!cfg || !out || cap < 64u)
        return -1;

    char sip[20], smask[20], sgw[20], sdns[20], stftp[20];
    pb_fmt_ipv4(cfg->ip,          sip,   sizeof(sip));
    pb_fmt_ipv4(cfg->mask,        smask, sizeof(smask));
    pb_fmt_ipv4(cfg->gw,          sgw,   sizeof(sgw));
    pb_fmt_ipv4(cfg->dns,         sdns,  sizeof(sdns));
    pb_fmt_ipv4(cfg->tftp_server, stftp, sizeof(stftp));

    int n = snprintf(out, cap,
        "# PanoBoot Configuration\n"
        "timeout=%u\n"
        "autoboot=%u\n"
        "boot_source=%s\n"
        "kernel=%s\n"
        "ramdisk=%s\n"
        "bootargs=%s\n"
        "net_mode=%s\n"
        "ip=%s\n"
        "mask=%s\n"
        "gw=%s\n"
        "dns=%s\n"
        "tftp_server=%s\n"
        "tftp_port=%u\n"
        "tftp_kernel=%s\n"
        "tftp_ramdisk=%s\n"
        "usb_kernel=%s\n"
        "usb_ramdisk=%s\n",
        (unsigned)cfg->timeout,
        (unsigned)cfg->autoboot,
        cfg->boot_source,
        cfg->kernel,
        cfg->ramdisk,
        cfg->bootargs,
        cfg->net_mode,
        sip, smask, sgw, sdns, stftp,
        (unsigned)cfg->tftp_port,
        cfg->tftp_kernel,
        cfg->tftp_ramdisk,
        cfg->usb_kernel,
        cfg->usb_ramdisk);
    if (n < 0 || (uint32_t)n >= cap)
        return -2;
    if (out_len)
        *out_len = (uint32_t)n;
    return 0;
}
