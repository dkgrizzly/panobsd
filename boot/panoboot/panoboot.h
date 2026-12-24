// SPDX-License-Identifier: GPL-3.0-or-later
// Stage-2 PanoBoot Shared Structures, Memory Map & Console API

#ifndef PANOBOOT_H
#define PANOBOOT_H

#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>

#define PANOBSD_BOOTINFO_MAGIC    0x50425344u // "PBSD"
#define PANOBSD_BOOTINFO_VERSION  1u
#define PANOBSD_MSGBUF_MAGIC      0x063061u
#define PANOBSD_MSGBUF_BSIZE      (4096u - 12u)
#define PANOBSD_WARMBOOT_MAGIC    0x50425742u // "PBWB"
#define PANOBSD_WARM_F_PANIC      0x00000001u
#define PANOBSD_WARM_F_REBOOT     0x00000002u

#ifdef PANOBOOT_G1
// Fixed physical LPDDR layout during Stage-2 panoboot-g1 (G1, 32 MB)
#define PANOBOOT_MEM_SIZE         0x02000000u
#define PANOBOOT_KERNEL_BASE      0x40000000u
#define PANOBOOT_KERNEL_LIMIT     0x40800000u // 8 MB kernel window
#define PANOBOOT_RAMDISK_ADDR     0x41400000u
#define PANOBOOT_RAMDISK_MAX      0x00400000u // 4 MB
#define PANOBOOT_STAGE_ADDR       0x41A00000u
#define PANOBOOT_STAGE_MAX        0x003E0000u // ~3.875 MB
#define PANOBOOT_SPIFS_CACHE_ADDR 0x41DE0000u // 64 KB M25P80 sector RMW cache
#define PANOBOOT_STACK_TOP        0x41DFFFE0u
#define PANOBOOT_LOAD_ADDR        0x41E00000u
#define PANOBOOT_FB_OFFSET        0x01F00000u
#define PANOBOOT_FB_PHYS          0x41F00000u
#define PANOBOOT_FB_CPU_ADDR      0x61F00000u // Uncached D-port alias
#define PANOBSD_BOOTINFO_ADDR     0x41FF0000u
#define PANOBSD_MSGBUF_ADDR       0x41FF1000u
#define PANOBSD_MSGBUF_UNCACHED   0x61FF1000u
#define PANOBSD_WARMBOOT_ADDR     0x41FF2000u
#define PANOBSD_WARMBOOT_UNCACHED 0x61FF2000u
#else
// Fixed physical DDR2 layout during Stage-2 panoboot (G2 Rev B, 128 MB)
#define PANOBOOT_MEM_SIZE         0x08000000u
#define PANOBOOT_KERNEL_BASE      0x40000000u
#define PANOBOOT_KERNEL_LIMIT     0x41000000u
#define PANOBOOT_RAMDISK_ADDR     0x41000000u
#define PANOBOOT_RAMDISK_MAX      0x02000000u // 32 MB
#define PANOBOOT_STAGE_ADDR       0x45000000u
#define PANOBOOT_STAGE_MAX        0x00800000u // 8 MB
#define PANOBOOT_SPIFS_CACHE_ADDR 0x46D00000u // 256 KB M25P128 sector RMW cache
#define PANOBOOT_STACK_TOP        0x46DFFFE0u
#define PANOBOOT_LOAD_ADDR        0x46E00000u
#define PANOBOOT_FB_OFFSET        0x07000000u
#define PANOBOOT_FB_PHYS          0x47000000u
#define PANOBOOT_FB_CPU_ADDR      0x67000000u // Uncached D-port alias
#define PANOBSD_BOOTINFO_ADDR     0x46FF0000u
#define PANOBSD_MSGBUF_ADDR       0x46FF1000u
#define PANOBSD_MSGBUF_UNCACHED   0x66FF1000u
#define PANOBSD_WARMBOOT_ADDR     0x46FF2000u
#define PANOBSD_WARMBOOT_UNCACHED 0x66FF2000u
#endif

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t sys_id;
    uint32_t mem_base;
    uint32_t mem_size;
    uint32_t kernel_phys_base;
    uint32_t kernel_phys_end;
    uint32_t ramdisk_phys;
    uint32_t ramdisk_size;
    uint32_t fb_phys;
    uint16_t fb_width;
    uint16_t fb_height;
    uint16_t fb_pitch;
    uint16_t fb_bpp;
    uint8_t  net_valid;
    uint8_t  mac[6];
    uint8_t  net_dhcp;
    uint32_t reserved0;
    uint32_t ip_addr;
    uint32_t netmask;
    uint32_t gateway;
    uint32_t dns_addr;
    uint32_t tftp_server;
    uint32_t gw_version;
    uint32_t gw_git_rev;
    uint8_t  edid_valid;
    uint8_t  edid_raw[128];
    uint8_t  reserved1[3];
    char     bootfile[64];
    char     bootargs[192];
    uint32_t crc32;
} panobsd_bootinfo_t;

typedef struct __attribute__((packed)) {
    uint32_t msg_magic;
    uint32_t msg_bufx;
    uint32_t msg_bufr;
    char     msg_bufc[PANOBSD_MSGBUF_BSIZE];
} panobsd_msgbuf_raw_t;

typedef struct {
    uint32_t magic;
    uint32_t flags;
    uint32_t howto;
    uint32_t uptime_sec;
    uint32_t msgbuf_phys;
    char     panic_msg[192];
} panobsd_warmboot_t;

typedef struct {
    uint32_t timeout;
    uint8_t  autoboot;
    char     boot_source[16];
    char     kernel[64];
    char     ramdisk[64];
    char     bootargs[192];
    char     net_mode[16];
    uint32_t ip;
    uint32_t mask;
    uint32_t gw;
    uint32_t dns;
    uint32_t tftp_server;
    uint16_t tftp_port;
    char     tftp_kernel[64];
    char     tftp_ramdisk[64];
    char     usb_kernel[64];
    char     usb_ramdisk[64];
} panoboot_cfg_t;

void     panoboot_putc(char c);
void     panoboot_puts(const char *s);
void     panoboot_printf(const char *fmt, ...);
void     panoboot_set_capture(char *buf, uint32_t cap, uint32_t *out_len);
void     panoboot_run_cmd(const char *line);
void     panoboot_jump_kernel(uint32_t entry_phys, uint32_t bootinfo_phys, uint32_t magic);

#endif
