// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC SoC Hardware Register Definitions (SPEC-000 / SPEC-002 / SPEC-003)

#ifndef PANOVNC_REGS_H
#define PANOVNC_REGS_H

#include <stdint.h>

#define REG32(addr) (*(volatile uint32_t *)(addr))

// System / Timer / IRQ (0x1000_0000)
#define SYS_BASE          0x10000000u
#define REG_SYS_ID        REG32(SYS_BASE + 0x00u)
#define REG_SYS_STATUS    REG32(SYS_BASE + 0x04u)
#define REG_CACHE_CTRL    REG32(SYS_BASE + 0x08u)
#define REG_SOFT_RESET    REG32(SYS_BASE + 0x0Cu)
#define SOFT_RESET_MAGIC  0x52535401u
#define REG_TIME_US_LO    REG32(SYS_BASE + 0x10u)
#define REG_TIME_US_HI    REG32(SYS_BASE + 0x14u)
#define REG_MTIMECMP_LO   REG32(SYS_BASE + 0x18u)
#define REG_MTIMECMP_HI   REG32(SYS_BASE + 0x1Cu)
#define REG_IRQ_PENDING   REG32(SYS_BASE + 0x20u)
#define REG_IRQ_ENABLE    REG32(SYS_BASE + 0x24u)
#define REG_LPDDR_CAL     REG32(SYS_BASE + 0x28u)
#define REG_GW_VERSION    REG32(SYS_BASE + 0x2Cu)
#define REG_GW_GIT_REV    REG32(SYS_BASE + 0x30u)

#ifndef PV_FW_VERSION
#define PV_FW_VERSION     "0.1.0"
#endif
#ifndef PV_FW_GIT_REV
#define PV_FW_GIT_REV     "00000000"
#endif
#ifndef PV_FW_GIT_DIRTY
#define PV_FW_GIT_DIRTY   0u
#endif

#define CACHE_FLUSH_I           (1u << 0)
#define CACHE_FLUSH_D           (1u << 1)
#define SYS_STAT_CRYPTO_PRESENT (1u << 2)

// GPIO + Debug UART (0x1000_1000)
#define GPIO_BASE         0x10001000u
#define REG_GPIO_OUT      REG32(GPIO_BASE + 0x00u)
#define REG_GPIO_IN       REG32(GPIO_BASE + 0x04u)
#define REG_GPIO_IRQ_EN   REG32(GPIO_BASE + 0x08u)
#define REG_GPIO_IRQ_STAT REG32(GPIO_BASE + 0x0Cu)
#define REG_UART_DATA     REG32(GPIO_BASE + 0x10u)
#define REG_UART_STATUS   REG32(GPIO_BASE + 0x14u)
#define REG_UART_BAUD_DIV REG32(GPIO_BASE + 0x18u)
#define REG_GPIO_LED_PWM  REG32(GPIO_BASE + 0x1Cu)

#define LED_RED_BIT       (1u << 0)
#define LED_GREEN_BIT     (1u << 1)
#define LED_BLUE_BIT      (1u << 2)
#define GPIO_LED_PWM_EN   (1u << 24)
#define GPIO_USB_RST_N    (1u << 4)
#define GPIO_UHUB_RST_N   (1u << 5)
#define GPIO_ETH_RST_N    (1u << 6)
#define UART_TX_FULL      (1u << 0)
#define UART_TX_EMPTY     (1u << 1)
#define UART_RX_EMPTY     (1u << 2)

// SPI Flash Master (0x1000_2000)
#define SPI_BASE          0x10002000u
#define REG_SPI_CTRL      REG32(SPI_BASE + 0x00u)
#define REG_SPI_STATUS    REG32(SPI_BASE + 0x04u)
#define REG_SPI_TXRX      REG32(SPI_BASE + 0x08u)
#define REG_SPI_TXRX32    REG32(SPI_BASE + 0x0Cu)

#define SPI_CS_ASSERT     (1u << 0)
#define SPI_BUSY          (1u << 0)

// IDT ICS307M (G1 Pixel Clock) + I2C Master (0x1000_3000)
#define IDT_I2C_BASE      0x10003000u
#define REG_IDT_WORD      REG32(IDT_I2C_BASE + 0x00u)
#define REG_IDT_STATUS    REG32(IDT_I2C_BASE + 0x04u)
#define REG_I2C_CTRL      REG32(IDT_I2C_BASE + 0x10u)
#define REG_I2C_CMD       REG32(IDT_I2C_BASE + 0x14u)
#define REG_I2C_STATUS    REG32(IDT_I2C_BASE + 0x18u)

#define IDT_BUSY          (1u << 0)
#define IDT_WORD_VGA_640x480_25175KHZ 0x325CACu

// Display Controller, 2D Blitter & 64x64 Hardware Cursor (0x1000_6000 - 0x1000_7FFF)
#define VID_BASE          0x10006000u
#define REG_VID_CTRL(h)     REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x00u)
#define REG_VID_STATUS(h)   REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x04u)
#define REG_VID_FB_BASE(h)  REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x08u)
#define REG_VID_FB_PITCH(h) REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x0Cu)
#define REG_VID_DDC         REG32(VID_BASE + 0x10u)
#define REG_VID_HTIM0(h)    REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x14u)
#define REG_VID_HTIM1(h)    REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x18u)
#define REG_VID_VTIM0(h)    REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x1Cu)
#define REG_VID_VTIM1(h)    REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x20u)
#define REG_VID_ORIGIN(h)   REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x24u)
#define REG_VID_CLK_PROG(h) REG32(VID_BASE + ((uint32_t)(h) << 8) + 0x28u)

#define VID_CTRL_EN           (1u << 0)
#define VID_CTRL_BLANK        (1u << 1)
#define VID_CTRL_TEST_PAT     (1u << 2)
#define VID_CTRL_VSYNC_IRQ_EN (1u << 3)
#define VID_CTRL_EXT_PIXCLK   (1u << 4)
#define VID_CTRL_FMT_RGB888   (1u << 5)
#define VID_CTRL_HSYNC_POS    (1u << 6)
#define VID_CTRL_VSYNC_POS    (1u << 7)
#define VID_CTRL_BLIT_IRQ_EN  (1u << 8)
#define VID_CTRL_MIRROR_H0    (1u << 8)
#define VID_CTRL_FMT_PAL8     (1u << 9)

#define VID_STAT_VBLANK_IRQ    (1u << 0)
#define VID_STAT_DMA_OVERRUN   (1u << 1)
#define VID_STAT_IN_VBLANK     (1u << 2)
#define VID_STAT_BLIT_BUSY     (1u << 3)
#define VID_STAT_BLIT_DONE_IRQ (1u << 4)
#define VID_STAT_CLK_LOCKED    (1u << 5)
#define VID_STAT_CLK_PROG_BUSY (1u << 6)
#define VID_STAT_DUAL_HEAD_CAP (1u << 16)

#define VID_DDC_SCL_OE_N      (1u << 0)
#define VID_DDC_SDA_OE_N      (1u << 1)
#define VID_DDC_ENC_SCL_OE_N  (1u << 2)
#define VID_DDC_ENC_SDA_OE_N  (1u << 3)
#define VID_DDC_SCL_IN        (1u << 8)
#define VID_DDC_SDA_IN        (1u << 9)
#define VID_DDC_ENC_SCL_IN    (1u << 10)
#define VID_DDC_ENC_SDA_IN    (1u << 11)

// Hardware 2D Blitter (0x1000_6200)
#define REG_BLIT_CTRL     REG32(VID_BASE + 0x200u)
#define REG_BLIT_DST_BASE REG32(VID_BASE + 0x204u)
#define REG_BLIT_SRC_BASE REG32(VID_BASE + 0x208u)
#define REG_BLIT_PITCH    REG32(VID_BASE + 0x20Cu)
#define REG_BLIT_SRC_XY   REG32(VID_BASE + 0x210u)
#define REG_BLIT_DST_XY   REG32(VID_BASE + 0x214u)
#define REG_BLIT_SIZE     REG32(VID_BASE + 0x218u)
#define REG_BLIT_COLOR    REG32(VID_BASE + 0x21Cu)

#define BLIT_OP_FILL      1u
#define BLIT_OP_COPY      2u
#define BLIT_FMT_RGB888   (1u << 2)
#define BLIT_FMT_PAL8     (1u << 3)

// Framebuffer 256-entry CLUT Palette (0x1000_6800..0x1000_6BFC, 0x00RRGGBB)
#define REG_FB_PAL(i)     REG32(VID_BASE + 0x800u + (((uint32_t)(i) & 0xFFu) << 2))

// Hardware 64x64 ARGB Cursor (0x1000_6280, Palette 0x400, Bitmap 0x1000)
#define REG_CUR_CTRL      REG32(VID_BASE + 0x280u)
#define REG_CUR_POS       REG32(VID_BASE + 0x284u)
#define REG_CUR_HOTSPOT   REG32(VID_BASE + 0x288u)
#define REG_CUR_PAL(i)    REG32(VID_BASE + 0x400u + (((uint32_t)(i) & 0xFFu) << 2))
#define REG_CUR_BITMAP(w) REG32(VID_BASE + 0x1000u + (((uint32_t)(w) & 0x3FFu) << 2))

#define IRQ_BIT_GPIO_BTN  (1u << 0)
#define IRQ_BIT_VGA       (1u << 2)
#define IRQ_BIT_USB       (1u << 3)
#define IRQ_BIT_ETH       (1u << 4)

// Ethernet 10/100 MII + 1000M GMII MAC & MDIO (0x1000_5000)
#define ETH_BASE          0x10005000u
#define REG_ETH_CTRL      REG32(ETH_BASE + 0x000u)
#define REG_ETH_STATUS    REG32(ETH_BASE + 0x004u)
#define REG_ETH_RX_LEN    REG32(ETH_BASE + 0x008u)
#define REG_ETH_RX_POP    REG32(ETH_BASE + 0x00Cu)
#define REG_ETH_TX_PUSH   REG32(ETH_BASE + 0x010u)
#define REG_ETH_MDIO_CMD  REG32(ETH_BASE + 0x014u)
#define REG_ETH_MDIO_DATA REG32(ETH_BASE + 0x018u)
#define REG_ETH_RX_DROPS  REG32(ETH_BASE + 0x01Cu)
#define REG_ETH_TX_COUNT  REG32(ETH_BASE + 0x020u)
#define REG_ETH_RX_COUNT  REG32(ETH_BASE + 0x024u)
#define ETH_BUF_PTR       ((volatile uint32_t *)(ETH_BASE + 0x800u))

#define ETH_CTRL_RX_EN    (1u << 0)
#define ETH_CTRL_TX_EN    (1u << 1)
#define ETH_CTRL_IRQ_RX   (1u << 2)
#define ETH_CTRL_IRQ_TX   (1u << 3)
#define ETH_CTRL_GMII     (1u << 4)
#define ETH_CTRL_SOFT_RST (1u << 31)

#define ETH_STAT_RX_AVAIL (1u << 0)
#define ETH_STAT_TX_READY (1u << 1)
#define ETH_STAT_MDIO_BSY (1u << 2)
#define ETH_STAT_PHY_LINK (1u << 3)
#define ETH_STAT_PHY_INT  (1u << 4)
#define ETH_STAT_RX_FULL  (1u << 5)
#define ETH_STAT_TX_BUSY  (1u << 6)

#define ETH_MDIO_READ     (1u << 10)

// USB Host Bridge (0x2000_0000 ISP1761 Window + 0x2004_0000 Bridge/I2C)
#define USB_BASE              0x20000000u
#define USB_BRIDGE_BASE       0x20040000u
#define REG_USB_BRIDGE_CTRL   REG32(USB_BRIDGE_BASE + 0x00u)
#define REG_USB_BRIDGE_STATUS REG32(USB_BRIDGE_BASE + 0x04u)
#define REG_UHUB_I2C_OUT      REG32(USB_BRIDGE_BASE + 0x08u)

#define USB_BRIDGE_DCM_LOCKED (1u << 0)
#define USB_BRIDGE_IRQ_RAW    (1u << 1)
#define USB_BRIDGE_UHUB_HS    (1u << 2)
#define USB_BRIDGE_SCL_IN     (1u << 3)
#define USB_BRIDGE_SDA_IN     (1u << 4)
#define UHUB_I2C_SCL_OE_N     (1u << 0)
#define UHUB_I2C_SDA_OE_N     (1u << 1)

// Panologic G2 ULPI USB Host Registers (0x2000_0000 when BOARD_IS_G2())
#define REG_ULPI_ID           REG32(USB_BASE + 0x00u)
#define REG_ULPI_CTRL         REG32(USB_BASE + 0x04u)
#define REG_ULPI_STAT         REG32(USB_BASE + 0x08u)
#define REG_ULPI_PHY_REG      REG32(USB_BASE + 0x0Cu)
#define REG_ULPI_XFER         REG32(USB_BASE + 0x10u)
#define ULPI_TX_BUF(i)        REG32(USB_BASE + 0x40u + ((uint32_t)(i) * 4u))
#define ULPI_RX_BUF(i)        REG32(USB_BASE + 0x80u + ((uint32_t)(i) * 4u))
#define ULPI_DBG_BUF(i)       REG32(USB_BASE + 0xC0u + ((uint32_t)(i) * 4u))

#define ULPI_ID_MAGIC          0x554C5049u /* "ULPI" */
#define ULPI_CTRL_PHY_RST_N    (1u << 0)
#define ULPI_CTRL_SOF_EN       (1u << 2)
#define ULPI_CTRL_LS_PRE       (1u << 3)

#define ULPI_STAT_BUSY         (1u << 0)
#define ULPI_STAT_LINE_SHIFT   1u
#define ULPI_STAT_LINE_MASK    (0x3u << 1)
#define ULPI_STAT_VBUS_VALID   (1u << 3)
#define ULPI_STAT_RX_OK        (1u << 4)
#define ULPI_STAT_RX_TMO       (1u << 5)
#define ULPI_STAT_RX_CRC_ERR   (1u << 6)
#define ULPI_STAT_RX_PID_SHIFT 8u
#define ULPI_STAT_RX_LEN_SHIFT 12u
#define ULPI_STAT_SOF_SHIFT    19u

#define ULPI_PHY_RD            (1u << 14)
#define ULPI_PHY_ADDR_SHIFT    8u

#define ULPI_XFER_LEN_MASK     0x7Fu
#define ULPI_XFER_EP_SHIFT     7u
#define ULPI_XFER_ADDR_SHIFT   11u
#define ULPI_XFER_PID_SHIFT    18u
#define ULPI_XFER_DATA1        (1u << 22)
#define ULPI_XFER_HAS_DATA     (1u << 23)
#define ULPI_XFER_SEND_ACK     (1u << 24)

// Scratchpad SRAM (0x3000_0000, 16 KB) & DRAM Aliases
#define SCRATCH_SRAM_BASE       0x30000000u
#define SCRATCH_SRAM_SIZE       (16u * 1024u)
#define DRAM_CACHED_BASE        0x40000000u
#define DRAM_UNCACHED_BASE      0x60000000u
#define NETBOOT_SCRATCH_RX      0x61FC0000u
#define NETBOOT_SCRATCH_TX      0x61FC0800u
#define SPIFS_SECTOR_CACHE_ADDR 0x41F00000u
#define BOOT_INFO_ADDR          0x41FFF000u
#define BOOT_INFO_UNCACHED      0x61FFF000u

// Board System IDs (SPEC-000)
#define SYS_ID_G1               0x50560001u
#define SYS_ID_G2               0x50560002u
#define SYS_ID_G2C              0x50560102u

#ifdef __riscv
#define BOARD_IS_G2()           (REG_SYS_ID == SYS_ID_G2 || REG_SYS_ID == SYS_ID_G2C)
#define BOARD_IS_G2C()          (REG_SYS_ID == SYS_ID_G2C)
#elif defined(PANOVNC_HOST_BOARD_HOOK)
extern int panovnc_host_is_g2(void);
#define BOARD_IS_G2()           (panovnc_host_is_g2() != 0)
#define BOARD_IS_G2C()          (panovnc_host_is_g2() == 2)
#else
#define BOARD_IS_G2()           (0)
#define BOARD_IS_G2C()          (0)
#endif

// SPI Flash Layouts (SPEC-003)
#define PTFW_MAGIC                0x57465450u
#define PTFW_VERSION              1u
#define PTFW_FLAG_LZ4             (1u << 0)
#define PTFW_FLASH_OFFSET         0x000C0000u
#define PTFW_MAX_SLOT             (192u * 1024u)

#define G2_GATEWARE_FLASH_OFFSET  0x00480000u
#define G2_GATEWARE_MAX_SLOT      0x00440000u
#define G2_FACTORY_MAC_OFFSET     0x008C000Du
#define G2_PTFW_FLASH_OFFSET      0x00900000u
#define G2_PTFW_MAX_SLOT          0x00040000u
#define G2_PTCF_FLASH_OFFSET      0x00940000u
#define G2_LDR_SETTINGS_OFFSET    0x00FC0000u

#define G2C_GATEWARE_FLASH_OFFSET 0x00280000u
#define G2C_GATEWARE_MAX_SLOT     0x00330000u
#define G2C_PTFW_FLASH_OFFSET     0x005B0000u
#define G2C_PTFW_MAX_SLOT         0x00040000u
#define G2C_PTCF_FLASH_OFFSET     0x005F0000u
#define G2C_FACTORY_MAC_OFFSET_A  0x006C000Du
#define G2C_FACTORY_MAC_OFFSET_B  0x006B000Du
#define G2C_LDR_SETTINGS_OFFSET   0x007F0000u

#define G1_FLASH_SECTOR_SIZE      0x00010000u
#define G2_FLASH_SECTOR_SIZE      0x00040000u
#define G2C_FLASH_SECTOR_SIZE     0x00010000u

static inline uint32_t gateware_flash_offset(void) { return BOARD_IS_G2C() ? G2C_GATEWARE_FLASH_OFFSET : (BOARD_IS_G2() ? G2_GATEWARE_FLASH_OFFSET : 0x00000000u); }
static inline uint32_t gateware_max_slot(void)     { return BOARD_IS_G2C() ? G2C_GATEWARE_MAX_SLOT     : (BOARD_IS_G2() ? G2_GATEWARE_MAX_SLOT     : 0x000C0000u); }
static inline uint32_t ptfw_flash_offset(void)     { return BOARD_IS_G2C() ? G2C_PTFW_FLASH_OFFSET     : (BOARD_IS_G2() ? G2_PTFW_FLASH_OFFSET     : PTFW_FLASH_OFFSET); }
static inline uint32_t ptfw_max_slot(void)         { return BOARD_IS_G2()  ? G2_PTFW_MAX_SLOT          : PTFW_MAX_SLOT; }
static inline uint32_t ptcf_flash_offset(void)     { return BOARD_IS_G2C() ? G2C_PTCF_FLASH_OFFSET     : (BOARD_IS_G2() ? G2_PTCF_FLASH_OFFSET     : 0x000F0000u); }
static inline uint32_t flash_sector_size(void)     { return BOARD_IS_G2C() ? G2C_FLASH_SECTOR_SIZE     : (BOARD_IS_G2() ? G2_FLASH_SECTOR_SIZE     : G1_FLASH_SECTOR_SIZE); }

#define PTCF_MAGIC        0x46435450u
#define PTCF_VERSION      1u
#define PTCF_V1_SIZE      32u

#define BOOT_INFO_MAGIC   0x49425450u
#define BOOT_INFO_VERSION 1u

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint32_t load_addr;
    uint32_t entry_addr;
    uint32_t payload_crc32;
    uint32_t header_crc32;
} ptfw_header_t;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t flags;
    uint8_t  mac[6];
    uint16_t reserved0;
    uint32_t static_ip;
    uint32_t static_mask;
    uint32_t static_gw;
    uint32_t crc32;
} ptcf_v1_cfg_t;

// -----------------------------------------------------------------------------
// Hardware Crypto Accelerator (0x1000_8000, 4 KB)
// -----------------------------------------------------------------------------
#define CRYPTO_BASE           0x10008000u
#define REG_CRYPTO_ID         REG32(CRYPTO_BASE + 0x000u)
#define REG_CRYPTO_CAP        REG32(CRYPTO_BASE + 0x004u)
#define REG_CRYPTO_AES_CTRL   REG32(CRYPTO_BASE + 0x010u)
#define REG_CRYPTO_AES_STAT   REG32(CRYPTO_BASE + 0x014u)
#define REG_CRYPTO_AES_KEY(i) REG32(CRYPTO_BASE + 0x020u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_AES_BLK(i) REG32(CRYPTO_BASE + 0x040u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_AES_RES(i) REG32(CRYPTO_BASE + 0x050u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_GHASH_CTRL REG32(CRYPTO_BASE + 0x080u)
#define REG_CRYPTO_GHASH_STAT REG32(CRYPTO_BASE + 0x084u)
#define REG_CRYPTO_GHASH_H(i) REG32(CRYPTO_BASE + 0x090u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_GHASH_X(i) REG32(CRYPTO_BASE + 0x0A0u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_GHASH_Y(i) REG32(CRYPTO_BASE + 0x0B0u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_CC_CTRL    REG32(CRYPTO_BASE + 0x100u)
#define REG_CRYPTO_CC_STAT    REG32(CRYPTO_BASE + 0x104u)
#define REG_CRYPTO_CC_KEY(i)  REG32(CRYPTO_BASE + 0x110u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_CC_IV(i)   REG32(CRYPTO_BASE + 0x130u + ((uint32_t)(i) * 4u))
#define REG_CRYPTO_CC_CTR     REG32(CRYPTO_BASE + 0x13Cu)
#define REG_CRYPTO_CC_OUT(i)  REG32(CRYPTO_BASE + 0x140u + ((uint32_t)(i) * 4u))

#define CRYPTO_ID_MAGIC       0x50544352u
#define CRYPTO_CAP_AES        (1u << 0)
#define CRYPTO_CAP_GHASH      (1u << 1)
#define CRYPTO_CAP_CHACHA     (1u << 2)
#define CRYPTO_CAP_AES_DEC    (1u << 3)
#define CRYPTO_AES_INIT       (1u << 0)
#define CRYPTO_AES_NEXT       (1u << 1)
#define CRYPTO_AES_ENC        (1u << 2)
#define CRYPTO_AES_KEY256     (1u << 3)
#define CRYPTO_STAT_READY     (1u << 0)
#define CRYPTO_STAT_VALID     (1u << 1)
#define CRYPTO_GHASH_CLR      (1u << 0)
#define CRYPTO_GHASH_NEXT     (1u << 1)
#define CRYPTO_GHASH_LOAD     (1u << 2)
#define CRYPTO_CC_INIT        (1u << 0)
#define CRYPTO_CC_NEXT        (1u << 1)
#define CRYPTO_CC_ROUNDS(r)   (((uint32_t)(r) & 0x1Fu) << 3)

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint8_t  mac[6];
    uint8_t  mode;
    uint8_t  reserved;
    uint32_t ip;
    uint32_t mask;
    uint32_t gw;
    uint32_t dns;
    uint32_t crc32;
} boot_info_t;

#endif
