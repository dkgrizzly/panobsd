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

#ifndef _RISCV_BOOTINFO_H_
#define _RISCV_BOOTINFO_H_

#define PANOBSD_BOOTINFO_MAGIC   0x50425344u
#define PANOBSD_BOOTINFO_VERSION 1u
#define PANOBSD_BOOTINFO_ADDR    0x46FF0000u
#define PANOBSD_MSGBUF_ADDR      0x46FF1000u
#define PANOBSD_WARMBOOT_ADDR    0x46FF2000u
#define PANOBSD_WARMBOOT_MAGIC   0x50425742u
#define PANOBSD_WARM_F_PANIC     0x00000001u
#define PANOBSD_WARM_F_REBOOT    0x00000002u
#define PANOBOOT_LOAD_ADDR       0x46E00000u

struct panobsd_bootinfo {
    u_int32_t magic;
    u_int32_t version;
    u_int32_t size;
    u_int32_t sys_id;
    u_int32_t mem_base;
    u_int32_t mem_size;
    u_int32_t kernel_phys_base;
    u_int32_t kernel_phys_end;
    u_int32_t ramdisk_phys;
    u_int32_t ramdisk_size;
    u_int32_t fb_phys;
    u_int16_t fb_width;
    u_int16_t fb_height;
    u_int16_t fb_pitch;
    u_int16_t fb_bpp;
    u_int8_t  net_valid;
    u_int8_t  mac[6];
    u_int8_t  net_dhcp;
    u_int32_t reserved0;
    u_int32_t ip_addr;
    u_int32_t netmask;
    u_int32_t gateway;
    u_int32_t dns_addr;
    u_int32_t tftp_server;
    u_int32_t gw_version;
    u_int32_t gw_git_rev;
    u_int8_t  edid_valid;
    u_int8_t  edid_raw[128];
    u_int8_t  reserved1[3];
    char      bootfile[64];
    char      bootargs[192];
    u_int32_t crc32;
} __attribute__((packed));

struct panobsd_warmboot {
    u_int32_t magic;
    u_int32_t flags;
    u_int32_t howto;
    u_int32_t uptime_sec;
    u_int32_t msgbuf_phys;
    char      panic_msg[192];
};

#ifdef KERNEL
extern struct panobsd_bootinfo bootinfo;
extern int bootinfo_valid;
extern u_int32_t panobsd_msgbuf_phys;
extern u_int32_t panobsd_warmboot_phys;
#endif

#endif /* _RISCV_BOOTINFO_H_ */
