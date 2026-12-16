// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot Bare-Metal Ethernet, ARP/IPv4/ICMP/DHCP/UDP, TFTP Client & UDP :5054 Server

#ifndef PANOBOOT_NET_BOOT_H
#define PANOBOOT_NET_BOOT_H

#include <stdint.h>
#include "panoboot.h"

#define NET_CTRL_UDP_PORT       5054u
#define NET_CTRL_CMD_DISCOVER   0x01u
#define NET_CTRL_CMD_BOOT_BEGIN 0x10u
#define NET_CTRL_CMD_BOOT_DATA  0x11u
#define NET_CTRL_CMD_BOOT_EXEC  0x12u
#define NET_CTRL_CMD_CONSOLE    0x20u
#define NET_CTRL_CMD_FLASH_READ 0x30u
#define NET_CTRL_CMD_FLASH_BEG  0x31u
#define NET_CTRL_CMD_FLASH_DAT  0x32u
#define NET_CTRL_CMD_FLASH_CMT  0x33u
#define NET_CTRL_CMD_REBOOT     0x34u
#define NET_CTRL_CMD_VFS_BEG    0x35u
#define NET_CTRL_CMD_VFS_DAT    0x36u
#define NET_CTRL_CMD_VFS_CMT    0x37u

typedef void (*net_boot_con_cb_t)(const char *cmd, char *reply, uint32_t cap, uint32_t *out_len);
typedef void (*net_boot_post_cb_t)(void);

#ifdef PANOBOOT_HOST_TEST
typedef int (*net_boot_host_tx_cb_t)(const uint8_t *frame, uint32_t len, void *ctx);
void net_boot_test_set_hooks(net_boot_host_tx_cb_t tx_cb, void *tx_ctx,
                             uint8_t *stage_buf, uint32_t stage_cap,
                             uint8_t *flash_mem, uint32_t flash_size);
void net_boot_test_set_time_ms(uint32_t now_ms);
void net_boot_test_inject_rx(const uint8_t *frame, uint32_t len);
void net_boot_test_poll_once(void);
int  net_boot_test_get_reboot_flag(void);
#endif

void     net_boot_init(const uint8_t mac[6], const panoboot_cfg_t *cfg, int wait_link_ms);
void     net_boot_poll(void);
uint32_t net_boot_now_ms(void);

int      net_boot_link_up(uint16_t *out_mbps);
int      net_boot_is_ready(void);
uint32_t net_boot_get_ip(void);
uint32_t net_boot_get_mask(void);
uint32_t net_boot_get_gw(void);
uint32_t net_boot_get_dns(void);
uint32_t net_boot_get_dhcp_siaddr(void);
void     net_boot_get_mac(uint8_t out[6]);
uint32_t net_boot_rx_count(void);
uint32_t net_boot_tx_count(void);

void     net_boot_set_con_cb(net_boot_con_cb_t cb, net_boot_post_cb_t post_cb);

// Blocking/polling RFC 1350 TFTP GET client (returns 0 on success)
int net_tftp_get(uint32_t server_ip, uint16_t port, const char *filename,
                 uint8_t *dst, uint32_t max_len, uint32_t *out_len);

#endif
