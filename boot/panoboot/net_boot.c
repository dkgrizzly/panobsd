// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot Ethernet MAC/MDIO, ARP, IPv4, ICMP, DHCP, RFC 1350 TFTP & UDP :5054 Server

#include "net_boot.h"
#include "spi_flash.h"
#include "spifs.h"
#include "libc_min.h"
#include "../rom/panovnc_regs.h"

#define ARP_TABLE_SIZE  8u
#define DHCP_SRV_PORT   67u
#define DHCP_CLI_PORT   68u
#define TFTP_DEF_PORT   69u
#define CTRL_HDR_SIZE   16u

#define CTRL_OK         0u
#define CTRL_ERR_ARG    1u
#define CTRL_ERR_STATE  2u
#define CTRL_ERR_CRC    3u
#define CTRL_ERR_PROT   4u
#define CTRL_ERR_FLASH  5u

typedef struct {
    uint32_t ip;
    uint8_t  mac[6];
    uint8_t  valid;
} arp_entry_t;

static uint8_t  g_mac[6];
static uint32_t g_ip          = 0u;
static uint32_t g_mask        = 0xFFFFFF00u;
static uint32_t g_gw          = 0u;
static uint32_t g_dns         = 0u;
static uint32_t g_siaddr      = 0u;
#ifndef PANOBOOT_HOST_TEST
static uint32_t g_phy_addr    = 0u;
#endif
static uint32_t g_rx_cnt      = 0u;
static uint32_t g_tx_cnt      = 0u;
static uint16_t g_ip_id       = 1u;
static uint8_t  g_dhcp_state  = 0u; // 0=idle/bound, 1=discover, 2=request
static uint32_t g_dhcp_xid    = 0x50420001u;
static uint32_t g_dhcp_srv    = 0u;
static uint32_t g_dhcp_offer  = 0u;
static uint32_t g_dhcp_omask  = 0xFFFFFF00u;
static uint32_t g_dhcp_ogw    = 0u;
static uint32_t g_dhcp_odns   = 0u;
static uint32_t g_dhcp_osia   = 0u;
static uint32_t g_dhcp_tmr_ms = 0u;
static uint8_t  g_dhcp_tries  = 0u;
static uint8_t  g_apipa_mode  = 0u;

static arp_entry_t g_arp[ARP_TABLE_SIZE];
static uint8_t __attribute__((aligned(4))) g_rx_pkt[1600];
static uint8_t __attribute__((aligned(4))) g_tx_pkt[1600];

static net_boot_con_cb_t  g_con_cb      = NULL;
static net_boot_post_cb_t g_con_post_cb = NULL;

static uint8_t  g_stage_active = 0u;
static uint8_t  g_stage_mode   = 0u; // 1=boot, 2=flash, 3=vfs
static uint32_t g_stage_off    = 0u;
static uint32_t g_stage_len    = 0u;
static uint32_t g_stage_rx     = 0u;
static char     g_stage_path[96];

// TFTP session state
typedef struct {
    int       active;
    int       done;
    int       err;
    uint32_t  srv_ip;
    uint16_t  srv_port;
    uint16_t  tid_port;
    uint16_t  local_port;
    uint16_t  expect_blk;
    uint8_t  *dst;
    uint32_t  max_len;
    uint32_t  rx_len;
    uint32_t  last_tx_ms;
    uint8_t   retries;
    uint8_t   tx_buf[128];
    uint32_t  tx_len;
} tftp_ctx_t;

static tftp_ctx_t g_tftp;

#ifdef PANOBOOT_HOST_TEST
static net_boot_host_tx_cb_t g_host_tx_cb    = NULL;
static void                 *g_host_tx_ctx   = NULL;
static uint8_t              *g_host_stage    = NULL;
static uint32_t              g_host_stage_sz = 0u;
static uint8_t              *g_host_flash    = NULL;
static uint32_t              g_host_flash_sz = 0u;
static uint32_t              g_host_time_ms  = 0u;
static int                   g_host_reboot   = 0;
#define HOST_RXQ_SLOTS 32u
static uint8_t               g_host_rxq[HOST_RXQ_SLOTS][1600];
static uint32_t              g_host_rxlen[HOST_RXQ_SLOTS];
static uint32_t              g_host_rq_hd    = 0u;
static uint32_t              g_host_rq_tl    = 0u;

void net_boot_test_set_hooks(net_boot_host_tx_cb_t tx_cb, void *tx_ctx,
                             uint8_t *stage_buf, uint32_t stage_cap,
                             uint8_t *flash_mem, uint32_t flash_size)
{
    g_host_tx_cb    = tx_cb;
    g_host_tx_ctx   = tx_ctx;
    g_host_stage    = stage_buf;
    g_host_stage_sz = stage_cap;
    g_host_flash    = flash_mem;
    g_host_flash_sz = flash_size;
    g_host_rq_hd    = 0u;
    g_host_rq_tl    = 0u;
    g_host_reboot   = 0;
}

void net_boot_test_set_time_ms(uint32_t now_ms)
{
    g_host_time_ms = now_ms;
}

void net_boot_test_inject_rx(const uint8_t *frame, uint32_t len)
{
    uint32_t nxt = (g_host_rq_tl + 1u) % HOST_RXQ_SLOTS;
    if (len > 1536u || nxt == g_host_rq_hd)
        return;
    memcpy(g_host_rxq[g_host_rq_tl], frame, len);
    g_host_rxlen[g_host_rq_tl] = len;
    g_host_rq_tl = nxt;
}

int net_boot_test_get_reboot_flag(void)
{
    return g_host_reboot;
}
#endif

static inline uint16_t rd16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static inline uint32_t rd32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static inline uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void wr16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static inline void wr32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static inline void wr32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

uint32_t net_boot_now_ms(void)
{
#ifdef PANOBOOT_HOST_TEST
    return g_host_time_ms;
#else
    uint32_t lo = REG_TIME_US_LO;
    uint32_t hi = REG_TIME_US_HI;
    uint32_t q  = lo / 1000u;
    uint32_t r  = lo - q * 1000u;
    return hi * 4294967u + q + ((hi * 296u + r) / 1000u);
#endif
}

static uint16_t csum_finish(uint32_t sum)
{
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

static uint32_t csum_add(uint32_t sum, const uint8_t *buf, uint32_t len)
{
    uint32_t i = 0u;
    while (i + 1u < len) {
        sum += rd16be(buf + i);
        i += 2u;
    }
    if (i < len)
        sum += ((uint32_t)buf[i] << 8);
    return sum;
}

static uint16_t ip_csum(const uint8_t *hdr, uint32_t len)
{
    return csum_finish(csum_add(0u, hdr, len));
}

static uint16_t l4_csum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto,
                        const uint8_t *seg, uint32_t seg_len)
{
    uint32_t sum = ((src_ip >> 16) & 0xFFFFu) + (src_ip & 0xFFFFu) +
                   ((dst_ip >> 16) & 0xFFFFu) + (dst_ip & 0xFFFFu) +
                   (uint32_t)proto + seg_len;
    sum = csum_add(sum, seg, seg_len);
    uint16_t c = csum_finish(sum);
    return (c == 0u) ? 0xFFFFu : c;
}

static void ll_tx(const uint8_t *frame, uint32_t len)
{
    if (len < 14u || len > 1536u)
        return;
    g_tx_cnt++;
#ifdef PANOBOOT_HOST_TEST
    if (g_host_tx_cb)
        (void)g_host_tx_cb(frame, len, g_host_tx_ctx);
#else
    uint32_t t0 = REG_TIME_US_LO;
    while ((REG_ETH_STATUS & ETH_STAT_TX_READY) == 0u) {
        if ((REG_TIME_US_LO - t0) > 50000u)
            return;
    }
    uint32_t words = (len + 3u) >> 2;
    volatile uint32_t *dst = ETH_BUF_PTR;
    for (uint32_t i = 0u; i < words; i++)
        dst[i] = rd32le(frame + i * 4u);
    REG_ETH_TX_PUSH = len;
#endif
}

static int ll_rx(uint8_t *out, uint32_t *len_out)
{
#ifdef PANOBOOT_HOST_TEST
    if (g_host_rq_hd == g_host_rq_tl)
        return 0;
    uint32_t len = g_host_rxlen[g_host_rq_hd];
    memcpy(out, g_host_rxq[g_host_rq_hd], len);
    g_host_rq_hd = (g_host_rq_hd + 1u) % HOST_RXQ_SLOTS;
    *len_out = len;
    g_rx_cnt++;
    return 1;
#else
    if ((REG_ETH_STATUS & ETH_STAT_RX_AVAIL) == 0u)
        return 0;
    uint32_t len = REG_ETH_RX_LEN & 0x7FFu;
    if (len < 14u || len > 1536u) {
        REG_ETH_RX_POP = 1u;
        return 0;
    }
    volatile uint32_t *src = ETH_BUF_PTR;
    uint32_t words = (len + 3u) >> 2;
    for (uint32_t i = 0u; i < words; i++)
        wr32le(out + i * 4u, src[i]);
    REG_ETH_RX_POP = 1u;
    *len_out = len;
    g_rx_cnt++;
    return 1;
#endif
}

#ifndef PANOBOOT_HOST_TEST
static uint16_t mdio_read(uint32_t phy, uint32_t reg)
{
    uint32_t w = 0u;
    while ((REG_ETH_STATUS & ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return 0xFFFFu;
    REG_ETH_MDIO_CMD = ((phy & 0x1Fu) << 5) | (reg & 0x1Fu) | ETH_MDIO_READ;
    w = 0u;
    while ((REG_ETH_STATUS & ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return 0xFFFFu;
    return (uint16_t)(REG_ETH_MDIO_DATA & 0xFFFFu);
}

static void mdio_write(uint32_t phy, uint32_t reg, uint16_t val)
{
    uint32_t w = 0u;
    while ((REG_ETH_STATUS & ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
    if (w >= 100000u)
        return;
    REG_ETH_MDIO_CMD = ((uint32_t)val << 16) | ((phy & 0x1Fu) << 5) | (reg & 0x1Fu);
    w = 0u;
    while ((REG_ETH_STATUS & ETH_STAT_MDIO_BSY) && w++ < 100000u)
        ;
}

static void eth_phy_init(void)
{
    for (uint32_t a = 1u; a <= 32u; a++) {
        uint32_t p = a & 31u;
        uint16_t id = mdio_read(p, 2u);
        if (id != 0xFFFFu && id != 0x0000u) {
            g_phy_addr = p;
            break;
        }
    }
    uint16_t bmcr = mdio_read(g_phy_addr, 0u);
    if (bmcr != 0xFFFFu && (bmcr & 0x0C00u))
        mdio_write(g_phy_addr, 0u, (uint16_t)((bmcr & ~0x0C00u) | 0x1200u));
}

static void eth_sync_speed(uint16_t *out_mbps)
{
    uint32_t ctrl = REG_ETH_CTRL;
    if (!BOARD_IS_G2()) {
        ctrl &= ~ETH_CTRL_GMII;
        REG_ETH_CTRL = ctrl;
        if (out_mbps) {
            uint16_t id = mdio_read(g_phy_addr, 2u);
            if (id == 0x0022u) {
                uint16_t phyctrl = mdio_read(g_phy_addr, 31u);
                uint16_t opmode = (uint16_t)((phyctrl >> 2) & 7u);
                if (opmode == 1u || opmode == 5u)
                    *out_mbps = 10u;
                else if (opmode == 2u || opmode == 6u)
                    *out_mbps = 100u;
                else {
                    uint16_t anlpar = mdio_read(g_phy_addr, 5u);
                    *out_mbps = (anlpar != 0xFFFFu && (anlpar & 0x0180u)) ? 100u : 10u;
                }
            } else {
                *out_mbps = 100u;
            }
        }
        return;
    }
    if (mdio_read(g_phy_addr, 2u) == 0x0141u) {
        uint16_t ssr = mdio_read(g_phy_addr, 17u);
        uint16_t spd = (uint16_t)((ssr >> 14) & 3u);
        if (spd == 2u) {
            ctrl |= ETH_CTRL_GMII;
            if (out_mbps) *out_mbps = 1000u;
        } else {
            ctrl &= ~ETH_CTRL_GMII;
            if (out_mbps) *out_mbps = (spd == 1u) ? 100u : 10u;
        }
        REG_ETH_CTRL = ctrl;
    } else if (out_mbps) {
        *out_mbps = (ctrl & ETH_CTRL_GMII) ? 1000u : 100u;
    }
}
#endif

int net_boot_link_up(uint16_t *out_mbps)
{
#ifdef PANOBOOT_HOST_TEST
    if (out_mbps) *out_mbps = 1000u;
    return 1;
#else
    (void)mdio_read(g_phy_addr, 1u);
    uint16_t bmsr = mdio_read(g_phy_addr, 1u);
    int up = (bmsr != 0xFFFFu) ? ((bmsr & (1u << 2)) ? 1 : 0)
                               : ((REG_ETH_STATUS & ETH_STAT_PHY_LINK) ? 1 : 0);
    if (up)
        eth_sync_speed(out_mbps);
    return up;
#endif
}

static void arp_learn(uint32_t ip, const uint8_t mac[6])
{
    if (ip == 0u || ip == 0xFFFFFFFFu)
        return;
    for (uint32_t i = 0u; i < ARP_TABLE_SIZE; i++) {
        if (g_arp[i].valid && g_arp[i].ip == ip) {
            memcpy(g_arp[i].mac, mac, 6u);
            return;
        }
    }
    for (uint32_t i = 0u; i < ARP_TABLE_SIZE; i++) {
        if (!g_arp[i].valid) {
            g_arp[i].ip = ip;
            memcpy(g_arp[i].mac, mac, 6u);
            g_arp[i].valid = 1u;
            return;
        }
    }
    g_arp[0].ip = ip;
    memcpy(g_arp[0].mac, mac, 6u);
    g_arp[0].valid = 1u;
}

static uint32_t route_next_hop(uint32_t dst_ip)
{
    if (dst_ip == 0xFFFFFFFFu)
        return 0xFFFFFFFFu;
    if (g_ip != 0u && g_mask != 0u && (((dst_ip ^ g_ip) & g_mask) == 0u))
        return dst_ip;
    return (g_gw != 0u) ? g_gw : dst_ip;
}

static int arp_lookup(uint32_t ip, uint8_t mac_out[6])
{
    if (ip == 0xFFFFFFFFu) {
        memset(mac_out, 0xFFu, 6u);
        return 1;
    }
    for (uint32_t i = 0u; i < ARP_TABLE_SIZE; i++) {
        if (g_arp[i].valid && g_arp[i].ip == ip) {
            memcpy(mac_out, g_arp[i].mac, 6u);
            return 1;
        }
    }
    return 0;
}

static void arp_send(uint16_t op, const uint8_t dst_mac[6], uint32_t target_ip)
{
    uint8_t pkt[42];
    memset(pkt, 0, sizeof(pkt));
    memcpy(pkt + 0,  (op == 1u) ? (const void *)"\xFF\xFF\xFF\xFF\xFF\xFF" : dst_mac, 6u);
    memcpy(pkt + 6,  g_mac, 6u);
    wr16be(pkt + 12, 0x0806u);
    wr16be(pkt + 14, 1u);
    wr16be(pkt + 16, 0x0800u);
    pkt[18] = 6u;
    pkt[19] = 4u;
    wr16be(pkt + 20, op);
    memcpy(pkt + 22, g_mac, 6u);
    wr32be(pkt + 28, g_ip);
    memcpy(pkt + 32, (op == 1u) ? (const void *)"\0\0\0\0\0\0" : dst_mac, 6u);
    wr32be(pkt + 38, target_ip);
    ll_tx(pkt, 60u); // padded >= 60B minimum Ethernet frame
}

static int udp_send_raw(uint32_t dst_ip, uint16_t src_port, uint16_t dst_port,
                        const uint8_t *data, uint32_t len, const uint8_t *mac_override)
{
    if (len > 1472u)
        return -1;
    uint8_t dmac[6];
    if (mac_override) {
        memcpy(dmac, mac_override, 6u);
    } else {
        uint32_t nh = route_next_hop(dst_ip);
        if (!arp_lookup(nh, dmac)) {
            arp_send(1u, NULL, nh);
            return -2;
        }
    }

    uint32_t udp_len = 8u + len;
    uint32_t ip_len  = 20u + udp_len;
    memset(g_tx_pkt, 0, 14u + ip_len);
    memcpy(g_tx_pkt + 0, dmac, 6u);
    memcpy(g_tx_pkt + 6, g_mac, 6u);
    wr16be(g_tx_pkt + 12, 0x0800u);

    uint8_t *ip = g_tx_pkt + 14;
    ip[0] = 0x45u;
    wr16be(ip + 2, (uint16_t)ip_len);
    wr16be(ip + 4, g_ip_id++);
    wr16be(ip + 6, 0x4000u);
    ip[8] = 64u;
    ip[9] = 17u;
    wr32be(ip + 12, g_ip);
    wr32be(ip + 16, dst_ip);
    wr16be(ip + 10, ip_csum(ip, 20u));

    uint8_t *udp = ip + 20;
    wr16be(udp + 0, src_port);
    wr16be(udp + 2, dst_port);
    wr16be(udp + 4, (uint16_t)udp_len);
    if (len > 0u)
        memcpy(udp + 8, data, len);
    wr16be(udp + 6, l4_csum(g_ip, dst_ip, 17u, udp, udp_len));

    uint32_t frame_len = 14u + ip_len;
    if (frame_len < 60u) {
        memset(g_tx_pkt + frame_len, 0, 60u - frame_len);
        frame_len = 60u;
    }
    ll_tx(g_tx_pkt, frame_len);
    return 0;
}

static void dhcp_send_pkt(uint8_t msg_type, uint32_t req_ip, uint32_t srv_ip)
{
    uint8_t buf[300];
    memset(buf, 0, sizeof(buf));
    buf[0] = 1u; // BOOTREQUEST
    buf[1] = 1u; // Ethernet
    buf[2] = 6u;
    wr32be(buf + 4, g_dhcp_xid);
    wr16be(buf + 10, 0x8000u); // broadcast reply flag
    memcpy(buf + 28, g_mac, 6u);
    wr32be(buf + 236, 0x63825363u); // DHCP magic cookie

    uint32_t p = 240u;
    buf[p++] = 53u; buf[p++] = 1u; buf[p++] = msg_type;
    buf[p++] = 55u; buf[p++] = 4u; buf[p++] = 1u; buf[p++] = 3u; buf[p++] = 6u; buf[p++] = 66u;
    if (msg_type == 3u) {
        buf[p++] = 50u; buf[p++] = 4u; wr32be(buf + p, req_ip); p += 4u;
        buf[p++] = 54u; buf[p++] = 4u; wr32be(buf + p, srv_ip); p += 4u;
    }
    buf[p++] = 255u;
    (void)udp_send_raw(0xFFFFFFFFu, DHCP_CLI_PORT, DHCP_SRV_PORT, buf, p, NULL);
}

static void handle_dhcp_rx(const uint8_t *pay, uint32_t len)
{
    if (len < 244u || pay[0] != 2u || rd32be(pay + 4) != g_dhcp_xid)
        return;
    if (memcmp(pay + 28, g_mac, 6u) != 0 || rd32be(pay + 236) != 0x63825363u)
        return;

    uint32_t yiaddr = rd32be(pay + 16);
    uint32_t siaddr = rd32be(pay + 20);
    uint8_t  mtype  = 0u;
    uint32_t opt_mk = 0xFFFFFF00u, opt_gw = 0u, opt_dn = 0u, opt_srv = 0u;

    uint32_t i = 240u;
    while (i < len) {
        uint8_t code = pay[i++];
        if (code == 0u)
            continue;
        if (code == 255u)
            break;
        if (i >= len)
            break;
        uint8_t olen = pay[i++];
        if (i + olen > len)
            break;
        if (code == 53u && olen >= 1u) mtype   = pay[i];
        if (code == 1u  && olen >= 4u) opt_mk  = rd32be(pay + i);
        if (code == 3u  && olen >= 4u) opt_gw  = rd32be(pay + i);
        if (code == 6u  && olen >= 4u) opt_dn  = rd32be(pay + i);
        if (code == 54u && olen >= 4u) opt_srv = rd32be(pay + i);
        i += olen;
    }

    if (mtype == 2u && g_dhcp_state == 1u && yiaddr != 0u) {
        g_dhcp_offer  = yiaddr;
        g_dhcp_omask  = opt_mk;
        g_dhcp_ogw    = opt_gw;
        g_dhcp_odns   = opt_dn ? opt_dn : opt_gw;
        g_dhcp_srv    = opt_srv;
        g_dhcp_osia   = siaddr ? siaddr : opt_srv;
        g_dhcp_state  = 2u;
        g_dhcp_tries  = 0u;
        g_dhcp_tmr_ms = net_boot_now_ms() + 1000u;
        dhcp_send_pkt(3u, g_dhcp_offer, g_dhcp_srv);
    } else if (mtype == 5u && g_dhcp_state == 2u && yiaddr != 0u) {
        g_ip         = yiaddr;
        g_mask       = opt_mk;
        g_gw         = opt_gw ? opt_gw : g_dhcp_ogw;
        g_dns        = opt_dn ? opt_dn : g_dhcp_odns;
        g_siaddr     = siaddr ? siaddr : (opt_srv ? opt_srv : g_dhcp_osia);
        g_dhcp_state = 0u;
        g_apipa_mode = 0u;
    }
}

static uint8_t *get_stage_buf(uint32_t *cap)
{
#ifdef PANOBOOT_HOST_TEST
    *cap = g_host_stage_sz;
    return g_host_stage;
#else
    *cap = PANOBOOT_STAGE_MAX;
    return (uint8_t *)(uintptr_t)PANOBOOT_STAGE_ADDR;
#endif
}

static uint32_t get_sys_id(void)
{
#ifdef PANOBOOT_HOST_TEST
    return SYS_ID_G2;
#else
    return REG_SYS_ID;
#endif
}

static uint32_t get_rdid(void)
{
    return spi_flash_rdid();
}

static void send_ctrl_reply(uint32_t dst_ip, uint16_t dst_port, const uint8_t *src_mac,
                            uint8_t cmd, uint8_t status, uint32_t seq,
                            uint32_t arg0, uint32_t arg1,
                            const uint8_t *payload, uint32_t pay_len)
{
    uint8_t pkt[1440];
    if (pay_len > sizeof(pkt) - CTRL_HDR_SIZE)
        pay_len = sizeof(pkt) - CTRL_HDR_SIZE;
    pkt[0] = 'p';
    pkt[1] = 't';
    pkt[2] = cmd;
    pkt[3] = status;
    wr32le(pkt + 4,  seq);
    wr32le(pkt + 8,  arg0);
    wr32le(pkt + 12, arg1);
    if (pay_len > 0u && payload)
        memcpy(pkt + CTRL_HDR_SIZE, payload, pay_len);
    (void)udp_send_raw(dst_ip, NET_CTRL_UDP_PORT, dst_port, pkt, CTRL_HDR_SIZE + pay_len, src_mac);
}

static void handle_ctrl_udp(uint32_t src_ip, uint16_t src_port, const uint8_t *src_mac,
                            const uint8_t *data, uint32_t len)
{
    if (len < CTRL_HDR_SIZE || data[0] != 'P' || data[1] != 'T')
        return;

    uint8_t  cmd     = data[2];
    uint32_t seq     = rd32le(data + 4);
    uint32_t arg0    = rd32le(data + 8);
    uint32_t arg1    = rd32le(data + 12);
    const uint8_t *pay = data + CTRL_HDR_SIZE;
    uint32_t pay_len = len - CTRL_HDR_SIZE;

    uint32_t cap = 0u;
    uint8_t *stage  = get_stage_buf(&cap);
    uint32_t sys_id = get_sys_id();
    uint32_t rdid   = get_rdid();

    switch (cmd) {
    case NET_CTRL_CMD_DISCOVER: {
        uint8_t info[32];
        memset(info, 0, sizeof(info));
        memcpy(info, g_mac, 6u);
#ifdef PANOBOOT_HOST_TEST
        info[6] = 4u;
        info[7] = 1u;
        wr32le(info + 20u, g_host_time_ms * 1000u);
#else
        info[6] = (uint8_t)(REG_LPDDR_CAL & 0x07u);
        info[7] = (uint8_t)net_boot_link_up(NULL);
        wr32le(info + 20u, REG_TIME_US_LO);
#endif
        wr32le(info + 8u,  g_ip);
        wr32le(info + 12u, g_mask);
        wr32le(info + 16u, g_gw);
        wr32le(info + 24u, g_rx_cnt);
        wr32le(info + 28u, g_tx_cnt);
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, sys_id, rdid, info, 32u);
        break;
    }

    case NET_CTRL_CMD_CONSOLE: {
        char cmd_line[192];
        uint32_t clen = (pay_len < sizeof(cmd_line) - 1u) ? pay_len : (uint32_t)(sizeof(cmd_line) - 1u);
        if (clen > 0u)
            memcpy(cmd_line, pay, clen);
        cmd_line[clen] = '\0';

        char reply[1024];
        uint32_t rlen = 0u;
        if (g_con_cb) {
            g_con_cb(cmd_line, reply, sizeof(reply), &rlen);
        } else {
            memcpy(reply, "panoboot\n", 9u);
            rlen = 9u;
        }
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, sys_id, rdid,
                        (const uint8_t *)reply, rlen);
        if (g_con_post_cb)
            g_con_post_cb();
        break;
    }

    case NET_CTRL_CMD_FLASH_READ: {
#ifdef PANOBOOT_HOST_TEST
        uint32_t flash_lim = g_host_flash_sz ? (uint32_t)g_host_flash_sz : 0x01000000u;
#else
        uint32_t flash_lim = spi_flash_detect_bytes(rdid);
        if (flash_lim == 0u)
            flash_lim = BOARD_IS_G2() ? 0x01000000u : 0x00100000u;
#endif
        if (arg1 == 0u || arg1 > 512u || arg0 > flash_lim || arg1 > (flash_lim - arg0)) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, arg0, arg1, NULL, 0u);
            break;
        }
        uint8_t rbuf[512];
#ifdef PANOBOOT_HOST_TEST
        if (!g_host_flash || (arg0 + arg1) > g_host_flash_sz) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, arg0, arg1, NULL, 0u);
            break;
        }
        memcpy(rbuf, g_host_flash + arg0, arg1);
#else
        spi_flash_read(arg0, rbuf, arg1);
#endif
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, arg0, arg1, rbuf, arg1);
        break;
    }

    case NET_CTRL_CMD_BOOT_BEGIN: {
        if (arg0 == 0u || arg0 > cap) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, cap, 0u, NULL, 0u);
            break;
        }
        g_stage_active = 1u;
        g_stage_mode   = 1u;
        g_stage_off    = 0u;
        g_stage_len    = arg0;
        g_stage_rx     = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, arg0, 0u, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_FLASH_BEG: {
        if (!spi_flash_is_slot_allowed(sys_id, arg0, arg1)) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_PROT, seq, arg0, arg1, NULL, 0u);
            break;
        }
        if (arg1 > cap) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, cap, 0u, NULL, 0u);
            break;
        }
        g_stage_active = 1u;
        g_stage_mode   = 2u;
        g_stage_off    = arg0;
        g_stage_len    = arg1;
        g_stage_rx     = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, arg0, arg1, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_VFS_BEG: {
        if (arg0 == 0u || arg0 > cap || pay_len == 0u || pay_len >= sizeof(g_stage_path)) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, cap, pay_len, NULL, 0u);
            break;
        }
        memcpy(g_stage_path, pay, pay_len);
        g_stage_path[pay_len] = '\0';
        g_stage_active = 1u;
        g_stage_mode   = 3u;
        g_stage_off    = 0u;
        g_stage_len    = arg0;
        g_stage_rx     = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, arg0, pay_len, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_BOOT_DATA:
    case NET_CTRL_CMD_FLASH_DAT:
    case NET_CTRL_CMD_VFS_DAT: {
        uint8_t expect = (cmd == NET_CTRL_CMD_BOOT_DATA) ? 1u
                       : (cmd == NET_CTRL_CMD_FLASH_DAT) ? 2u : 3u;
        if (!g_stage_active || g_stage_mode != expect ||
            arg0 > g_stage_len || pay_len > (g_stage_len - arg0)) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_STATE, seq, arg0, pay_len, NULL, 0u);
            break;
        }
        if (pay_len > 0u)
            memcpy(stage + arg0, pay, pay_len);
        if (arg0 + pay_len > g_stage_rx)
            g_stage_rx = arg0 + pay_len;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, arg0 + pay_len, g_stage_rx, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_FLASH_CMT: {
        if (!g_stage_active || g_stage_mode != 2u || g_stage_rx < g_stage_len) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_STATE, seq, g_stage_rx, g_stage_len, NULL, 0u);
            break;
        }
        uint32_t crc = pb_crc32(stage, g_stage_len);
        if (arg0 != crc) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_CRC, seq, crc, arg0, NULL, 0u);
            break;
        }
        int wrc = -1;
#ifdef PANOBOOT_HOST_TEST
        if (g_host_flash && (g_stage_off + g_stage_len) <= g_host_flash_sz) {
            memcpy(g_host_flash + g_stage_off, stage, g_stage_len);
            wrc = 0;
        }
#else
        wrc = spi_flash_write_image(g_stage_off, stage, g_stage_len);
#endif
        g_stage_active = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, (wrc == 0) ? CTRL_OK : CTRL_ERR_FLASH,
                        seq, (uint32_t)wrc, crc, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_VFS_CMT: {
        if (!g_stage_active || g_stage_mode != 3u || g_stage_rx < g_stage_len) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_STATE, seq, g_stage_rx, g_stage_len, NULL, 0u);
            break;
        }
        uint32_t crc = pb_crc32(stage, g_stage_len);
        if (arg0 != crc) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_CRC, seq, crc, arg0, NULL, 0u);
            break;
        }
        int wrc = spifs_write_file(g_stage_path, stage, g_stage_len);
        g_stage_active = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, (wrc == 0) ? CTRL_OK : CTRL_ERR_FLASH,
                        seq, (uint32_t)wrc, crc, NULL, 0u);
        break;
    }

    case NET_CTRL_CMD_BOOT_EXEC: {
        if (!g_stage_active || g_stage_mode != 1u || g_stage_rx < g_stage_len) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_STATE, seq, g_stage_rx, g_stage_len, NULL, 0u);
            break;
        }
        uint32_t crc = pb_crc32(stage, g_stage_len);
        if (arg0 != 0u && arg0 != crc) {
            send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_CRC, seq, crc, arg0, NULL, 0u);
            break;
        }
        g_stage_active = 0u;
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, crc, g_stage_len, NULL, 0u);
#ifndef PANOBOOT_HOST_TEST
        if (g_stage_len <= 0x00200000u) {
            memcpy((void *)(uintptr_t)DRAM_CACHED_BASE, stage, g_stage_len);
            panoboot_jump_kernel(DRAM_CACHED_BASE, 0u, 0u);
        }
#endif
        break;
    }

    case NET_CTRL_CMD_REBOOT:
        (void)spifs_sync();
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_OK, seq, sys_id, 0u, NULL, 0u);
#ifdef PANOBOOT_HOST_TEST
        g_host_reboot = 1;
#else
        REG_SOFT_RESET = SOFT_RESET_MAGIC;
        for (;;)
            ;
#endif
        break;

    default:
        send_ctrl_reply(src_ip, src_port, src_mac, cmd, CTRL_ERR_ARG, seq, cmd, 0u, NULL, 0u);
        break;
    }
}

static void tftp_send_ack(uint16_t blk, const uint8_t *src_mac)
{
    uint8_t ack[4];
    wr16be(ack + 0, 4u); // TFTP ACK
    wr16be(ack + 2, blk);
    (void)udp_send_raw(g_tftp.srv_ip, g_tftp.local_port, g_tftp.tid_port, ack, 4u, src_mac);
}

static void handle_tftp_udp(uint32_t src_ip, uint16_t src_port, const uint8_t *src_mac,
                            const uint8_t *data, uint32_t len)
{
    if (!g_tftp.active || src_ip != g_tftp.srv_ip || len < 4u)
        return;

    uint16_t op = rd16be(data);
    if (op == 3u) { // DATA
        uint16_t blk = rd16be(data + 2);
        const uint8_t *chunk = data + 4u;
        uint32_t clen = len - 4u;
        if (clen > 512u)
            clen = 512u;

        if (blk == 1u && g_tftp.expect_blk == 1u)
            g_tftp.tid_port = src_port;
        if (g_tftp.tid_port != 0u && src_port != g_tftp.tid_port)
            return;

        if (blk == g_tftp.expect_blk) {
            if (clen > (g_tftp.max_len - g_tftp.rx_len)) {
                g_tftp.err    = -4;
                g_tftp.active = 0;
                return;
            }
            if (clen > 0u)
                memcpy(g_tftp.dst + g_tftp.rx_len, chunk, clen);
            g_tftp.rx_len += clen;
            tftp_send_ack(blk, src_mac);
            g_tftp.expect_blk++;
            g_tftp.last_tx_ms = net_boot_now_ms();
            g_tftp.retries    = 0u;
            if (clen < 512u) {
                g_tftp.done   = 1;
                g_tftp.active = 0;
            }
        } else if (blk < g_tftp.expect_blk) {
            tftp_send_ack(blk, src_mac);
        }
    } else if (op == 5u) { // ERROR
        g_tftp.err    = -3;
        g_tftp.active = 0;
    }
}

static void handle_arp_rx(const uint8_t *pkt, uint32_t len)
{
    if (len < 42u)
        return;
    uint16_t op = rd16be(pkt + 20);
    const uint8_t *sha = pkt + 22;
    uint32_t spa = rd32be(pkt + 28);
    uint32_t tpa = rd32be(pkt + 38);
    arp_learn(spa, sha);
    if (op == 1u && g_ip != 0u && tpa == g_ip)
        arp_send(2u, sha, spa);
}

static void handle_ipv4_rx(const uint8_t *pkt, uint32_t len)
{
    if (len < 34u)
        return;
    const uint8_t *ip = pkt + 14;
    if ((ip[0] >> 4) != 4u)
        return;
    uint32_t ihl = (uint32_t)(ip[0] & 0x0Fu) * 4u;
    if (ihl < 20u || 14u + ihl > len)
        return;
    uint16_t tot = rd16be(ip + 2);
    if (tot < ihl || 14u + tot > len)
        return;
    if (ip_csum(ip, ihl) != 0u)
        return;

    uint32_t src_ip = rd32be(ip + 12);
    uint32_t dst_ip = rd32be(ip + 16);
    arp_learn(src_ip, pkt + 6);

    const uint8_t *l4 = ip + ihl;
    uint32_t l4_len   = tot - ihl;
    uint8_t  proto    = ip[9];

    if (proto == 1u && g_ip != 0u && dst_ip == g_ip && l4_len >= 8u && l4[0] == 8u) {
        // ICMP Echo Reply
        if (14u + tot > sizeof(g_tx_pkt))
            return;
        memcpy(g_tx_pkt, pkt, 14u + tot);
        memcpy(g_tx_pkt + 0, pkt + 6, 6u);
        memcpy(g_tx_pkt + 6, g_mac, 6u);
        uint8_t *rip  = g_tx_pkt + 14;
        uint8_t *ricmp = rip + ihl;
        wr32be(rip + 12, g_ip);
        wr32be(rip + 16, src_ip);
        wr16be(rip + 10, 0u);
        wr16be(rip + 10, ip_csum(rip, ihl));
        ricmp[0] = 0u;
        wr16be(ricmp + 2, 0u);
        wr16be(ricmp + 2, ip_csum(ricmp, l4_len));
        uint32_t flen = 14u + tot;
        if (flen < 60u) {
            memset(g_tx_pkt + flen, 0, 60u - flen);
            flen = 60u;
        }
        ll_tx(g_tx_pkt, flen);
    } else if (proto == 17u && l4_len >= 8u) {
        uint16_t sport = rd16be(l4 + 0);
        uint16_t dport = rd16be(l4 + 2);
        uint16_t ulen  = rd16be(l4 + 4);
        if (ulen < 8u || ulen > l4_len)
            return;
        const uint8_t *upay = l4 + 8;
        uint32_t uplen      = (uint32_t)ulen - 8u;

        if (dport == DHCP_CLI_PORT) {
            handle_dhcp_rx(upay, uplen);
        } else if (g_ip != 0u && (dst_ip == g_ip || dst_ip == 0xFFFFFFFFu)) {
            if (dport == NET_CTRL_UDP_PORT)
                handle_ctrl_udp(src_ip, sport, pkt + 6, upay, uplen);
            else if (g_tftp.active && dport == g_tftp.local_port)
                handle_tftp_udp(src_ip, sport, pkt + 6, upay, uplen);
        }
    }
}

void net_boot_init(const uint8_t mac[6], const panoboot_cfg_t *cfg, int wait_link_ms)
{
    memcpy(g_mac, mac, 6u);
    memset(g_arp, 0, sizeof(g_arp));
    memset(&g_tftp, 0, sizeof(g_tftp));
    g_rx_cnt     = 0u;
    g_tx_cnt     = 0u;
    g_apipa_mode = 0u;
    g_siaddr     = 0u;

    if (cfg && strcmp(cfg->net_mode, "static") == 0 && cfg->ip != 0u) {
        g_ip   = cfg->ip;
        g_mask = cfg->mask ? cfg->mask : 0xFFFFFF00u;
        g_gw   = cfg->gw;
        g_dns  = cfg->dns ? cfg->dns : cfg->gw;
    } else {
        g_ip   = 0u;
        g_mask = 0xFFFFFF00u;
        g_gw   = 0u;
        g_dns  = 0u;
    }

#ifndef PANOBOOT_HOST_TEST
    REG_ETH_CTRL = ETH_CTRL_SOFT_RST;
    REG_ETH_CTRL = ETH_CTRL_RX_EN | ETH_CTRL_TX_EN | (BOARD_IS_G2() ? ETH_CTRL_GMII : 0u);
    eth_phy_init();
    if (wait_link_ms > 0) {
        uint32_t t0 = net_boot_now_ms();
        while ((uint32_t)(net_boot_now_ms() - t0) < (uint32_t)wait_link_ms) {
            if (net_boot_link_up(NULL))
                break;
        }
    }
#else
    (void)wait_link_ms;
#endif

    if (g_ip == 0u) {
        g_dhcp_state  = 1u;
        g_dhcp_tries  = 0u;
        g_dhcp_xid    = 0x50420000u | ((uint32_t)g_mac[4] << 8) | g_mac[5];
        g_dhcp_tmr_ms = net_boot_now_ms() + 1000u;
        dhcp_send_pkt(1u, 0u, 0u);
    } else {
        g_dhcp_state = 0u;
    }
}

void net_boot_poll(void)
{
    uint32_t len = 0u;
    for (int i = 0; i < 16 && ll_rx(g_rx_pkt, &len); i++) {
        uint16_t et = rd16be(g_rx_pkt + 12);
        if (et == 0x0806u)
            handle_arp_rx(g_rx_pkt, len);
        else if (et == 0x0800u)
            handle_ipv4_rx(g_rx_pkt, len);
    }

    uint32_t now = net_boot_now_ms();
    if (g_dhcp_state != 0u && (int32_t)(now - g_dhcp_tmr_ms) >= 0) {
        g_dhcp_tries++;
        if (g_dhcp_tries >= 4u) {
            if (!g_apipa_mode) {
                uint8_t a = (uint8_t)((g_mac[4] & 0xFEu) | 1u);
                uint8_t b = (uint8_t)((g_mac[5] == 0u || g_mac[5] == 255u) ? 42u : g_mac[5]);
                g_ip         = (169u << 24) | (254u << 16) | ((uint32_t)a << 8) | b;
                g_mask       = 0xFFFF0000u;
                g_gw         = 0u;
                g_dns        = 0u;
                g_apipa_mode = 1u;
            }
            g_dhcp_state = 0u;
        } else {
            g_dhcp_tmr_ms = now + 1000u;
            if (g_dhcp_state == 1u)
                dhcp_send_pkt(1u, 0u, 0u);
            else
                dhcp_send_pkt(3u, g_dhcp_offer, g_dhcp_srv);
        }
    }
}

#ifdef PANOBOOT_HOST_TEST
void net_boot_test_poll_once(void) { net_boot_poll(); }
#endif

int      net_boot_is_ready(void)      { return g_ip != 0u; }
uint32_t net_boot_get_ip(void)        { return g_ip; }
uint32_t net_boot_get_mask(void)      { return g_mask; }
uint32_t net_boot_get_gw(void)        { return g_gw; }
uint32_t net_boot_get_dns(void)       { return g_dns; }
uint32_t net_boot_get_dhcp_siaddr(void) { return g_siaddr; }
void     net_boot_get_mac(uint8_t out[6]) { memcpy(out, g_mac, 6u); }
uint32_t net_boot_rx_count(void)      { return g_rx_cnt; }
uint32_t net_boot_tx_count(void)      { return g_tx_cnt; }

void net_boot_set_con_cb(net_boot_con_cb_t cb, net_boot_post_cb_t post_cb)
{
    g_con_cb      = cb;
    g_con_post_cb = post_cb;
}

static uint32_t build_tftp_rrq(uint8_t *out, uint32_t cap, const char *filename)
{
    size_t flen = strlen(filename);
    if (2u + flen + 1u + 6u > cap)
        return 0u;
    wr16be(out + 0, 1u); // RRQ
    memcpy(out + 2, filename, flen + 1u);
    memcpy(out + 2u + flen + 1u, "octet", 6u);
    return (uint32_t)(2u + flen + 1u + 6u);
}

int net_tftp_get(uint32_t server_ip, uint16_t port, const char *filename,
                 uint8_t *dst, uint32_t max_len, uint32_t *out_len)
{
    if (server_ip == 0u || !filename || !filename[0] || !dst || max_len == 0u || g_ip == 0u)
        return -1;
    if (port == 0u)
        port = TFTP_DEF_PORT;

    memset(&g_tftp, 0, sizeof(g_tftp));
    g_tftp.tx_len = build_tftp_rrq(g_tftp.tx_buf, sizeof(g_tftp.tx_buf), filename);
    if (g_tftp.tx_len == 0u)
        return -1;

    g_tftp.active     = 1;
    g_tftp.srv_ip     = server_ip;
    g_tftp.srv_port   = port;
    g_tftp.local_port = (uint16_t)(49200u + (g_tx_cnt & 0x0FFFu));
    g_tftp.expect_blk = 1u;
    g_tftp.dst        = dst;
    g_tftp.max_len    = max_len;

    // Resolve ARP for server/gateway first
    uint32_t nh = route_next_hop(server_ip);
    uint8_t  mac_tmp[6];
    if (!arp_lookup(nh, mac_tmp)) {
        arp_send(1u, NULL, nh);
        uint32_t t0 = net_boot_now_ms();
        while (!arp_lookup(nh, mac_tmp) && (uint32_t)(net_boot_now_ms() - t0) < 1500u) {
            net_boot_poll();
#ifdef PANOBOOT_HOST_TEST
            g_host_time_ms += 10u;
#endif
        }
        if (!arp_lookup(nh, mac_tmp)) {
            g_tftp.active = 0;
            return -2;
        }
    }

    (void)udp_send_raw(g_tftp.srv_ip, g_tftp.local_port, g_tftp.srv_port,
                       g_tftp.tx_buf, g_tftp.tx_len, NULL);
    g_tftp.last_tx_ms = net_boot_now_ms();

    while (g_tftp.active) {
        net_boot_poll();
        if (!g_tftp.active)
            break;
        uint32_t now = net_boot_now_ms();
        if ((uint32_t)(now - g_tftp.last_tx_ms) >= 500u) {
            if (++g_tftp.retries > 8u) {
                g_tftp.err    = -5;
                g_tftp.active = 0;
                break;
            }
            if (g_tftp.expect_blk == 1u) {
                (void)udp_send_raw(g_tftp.srv_ip, g_tftp.local_port, g_tftp.srv_port,
                                   g_tftp.tx_buf, g_tftp.tx_len, NULL);
            } else {
                tftp_send_ack((uint16_t)(g_tftp.expect_blk - 1u), NULL);
            }
            g_tftp.last_tx_ms = now;
        }
#ifdef PANOBOOT_HOST_TEST
        g_host_time_ms += 50u;
#endif
    }

    if (g_tftp.done && g_tftp.err == 0) {
        if (out_len)
            *out_len = g_tftp.rx_len;
        return 0;
    }
    return (g_tftp.err != 0) ? g_tftp.err : -6;
}
