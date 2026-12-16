// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot Persistent Boot Configuration (/boot/boot.cfg) API

#ifndef PANOBOOT_BOOT_CFG_H
#define PANOBOOT_BOOT_CFG_H

#include "panoboot.h"

void boot_cfg_defaults(panoboot_cfg_t *cfg);
int  boot_cfg_parse(panoboot_cfg_t *cfg, const char *text, uint32_t len);
int  boot_cfg_serialize(const panoboot_cfg_t *cfg, char *out, uint32_t cap, uint32_t *out_len);
int  boot_cfg_set_kv(panoboot_cfg_t *cfg, const char *key, const char *val);
int  pb_parse_ipv4(const char *s, uint32_t *ip_out);
void pb_fmt_ipv4(uint32_t ip, char *buf, uint32_t cap);

#endif
