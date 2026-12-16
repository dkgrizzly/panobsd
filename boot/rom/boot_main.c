// SPDX-License-Identifier: GPL-3.0-or-later
// PanoVNC 8 KB BRAM Bootloader: SPI Flash / PTCF -> DRAM Calibrate -> LZ4 Boot (G1 & G2)

#include <stdint.h>
#include "panovnc_regs.h"
#include "boot_internal.h"

extern int lz4_decompress_stream(uint8_t (*read_byte)(void *), void *ctx,
                                 uint32_t comp_size, uint8_t *dst, uint32_t max_uncomp);

uint32_t g_gpio_rst_mask = 0u;

void set_leds(uint32_t led_bits)
{
    uint32_t cur = REG_GPIO_OUT & (GPIO_USB_RST_N | GPIO_UHUB_RST_N | GPIO_ETH_RST_N);
    REG_GPIO_OUT = g_gpio_rst_mask | cur | (led_bits & 7u);
}

void uart_putc(char c)
{
    while (REG_UART_STATUS & UART_TX_FULL) {
    }
    REG_UART_DATA = (uint32_t)(uint8_t)c;
}

void uart_puts(const char *s)
{
    while (*s) {
        uart_putc(*s++);
    }
}

void uart_puthex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4) {
        uint32_t n = (v >> i) & 0xFu;
        uart_putc((char)(n < 10u ? ('0' + n) : ('A' + n - 10u)));
    }
}

void uart_flush(void)
{
    while (!(REG_UART_STATUS & UART_TX_EMPTY)) {
    }
}

static inline uint8_t spi_xfer8(uint8_t v)
{
    REG_SPI_TXRX = (uint32_t)v;
    while (REG_SPI_STATUS & SPI_BUSY) {
    }
    return (uint8_t)REG_SPI_TXRX;
}

static void spi_begin_read(uint32_t flash_addr)
{
    REG_SPI_CTRL = (1u << 8) | SPI_CS_ASSERT;
    (void)spi_xfer8(0x03u);
    (void)spi_xfer8((uint8_t)(flash_addr >> 16));
    (void)spi_xfer8((uint8_t)(flash_addr >> 8));
    (void)spi_xfer8((uint8_t)flash_addr);
}

static void spi_end(void)
{
    REG_SPI_CTRL = (1u << 8);
}

static void spi_wakeup(void)
{
    REG_SPI_CTRL = (1u << 8) | SPI_CS_ASSERT;
    (void)spi_xfer8(0xFFu);
    spi_end();
    uint32_t t0 = REG_TIME_US_LO;
    while ((REG_TIME_US_LO - t0) < 10u) {
    }
    REG_SPI_CTRL = (1u << 8) | SPI_CS_ASSERT;
    (void)spi_xfer8(0xABu);
    (void)spi_xfer8(0x00u);
    (void)spi_xfer8(0x00u);
    (void)spi_xfer8(0x00u);
    (void)spi_xfer8(0xFFu);
    spi_end();
    t0 = REG_TIME_US_LO;
    while ((REG_TIME_US_LO - t0) < 100u) {
    }
}

static void spi_read_buf(uint32_t flash_addr, uint8_t *dst, uint32_t len)
{
    spi_begin_read(flash_addr);
    for (uint32_t i = 0; i < len; i++) {
        dst[i] = spi_xfer8(0xFFu);
    }
    spi_end();
}

static uint8_t spi_stream_byte(void *ctx)
{
    (void)ctx;
    return spi_xfer8(0xFFu);
}

uint32_t crc32_ieee(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static void halt_error(const char *msg)
{
    set_leds(LED_RED_BIT);
    uart_puts(msg);
    uart_flush();
    for (;;) {
    }
}

static void dram_calibrate(void)
{
    static const uint32_t pat[4] = {
        0xA55A1234u, 0x5AA55678u, 0x13579BDFu, 0x2468ACE0u
    };
    static const uint32_t taps[7] = { 4u, 3u, 5u, 2u, 6u, 1u, 0u };

    for (uint32_t i = 0; i < 4u; i++) {
        REG32(DRAM_UNCACHED_BASE + (i * 4u)) = pat[i];
        REG32(DRAM_UNCACHED_BASE + 16u + (i * 4u)) = ~pat[i];
    }

    for (uint32_t t = 0; t < 7u; t++) {
        uint32_t tap = taps[t];
        REG_LPDDR_CAL = tap;

        int ok = 1;
        for (uint32_t i = 0; i < 4u; i++) {
            if (REG32(DRAM_UNCACHED_BASE + (i * 4u)) != pat[i] ||
                REG32(DRAM_UNCACHED_BASE + 16u + (i * 4u)) != ~pat[i]) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            uart_puts("CAL TAP ");
            uart_putc((char)('0' + tap));
            uart_putc('\n');
            uart_flush();
            return;
        }
    }

    halt_error("CAL FAIL\n");
}

static void load_mac_from_flash(uint8_t mac[6])
{
    ptcf_v1_cfg_t cfg;
    uint8_t *bytes = (uint8_t *)&cfg;
    spi_read_buf(ptcf_flash_offset(), bytes, PTCF_V1_SIZE);

    if (cfg.magic == PTCF_MAGIC &&
        cfg.version == PTCF_VERSION &&
        crc32_ieee(bytes, PTCF_V1_SIZE - 4u) == cfg.crc32) {
        for (uint32_t i = 0; i < 6u; i++)
            mac[i] = cfg.mac[i];
        return;
    }

    if (BOARD_IS_G2C()) {
        uint8_t fac[3];
        spi_read_buf(G2C_FACTORY_MAC_OFFSET_A, fac, 3u);
        if ((fac[0] | fac[1] | fac[2]) == 0u || (fac[0] & fac[1] & fac[2]) == 0xFFu)
            spi_read_buf(G2C_FACTORY_MAC_OFFSET_B, fac, 3u);
        if ((fac[0] | fac[1] | fac[2]) != 0u && (fac[0] & fac[1] & fac[2]) != 0xFFu) {
            mac[0] = 0x00u; mac[1] = 0x1Cu; mac[2] = 0x02u;
            mac[3] = fac[0]; mac[4] = fac[1]; mac[5] = fac[2];
            return;
        }
    } else if (BOARD_IS_G2()) {
        uint8_t fac[3];
        spi_read_buf(G2_FACTORY_MAC_OFFSET, fac, 3u);
        if ((fac[0] | fac[1] | fac[2]) != 0u && (fac[0] & fac[1] & fac[2]) != 0xFFu) {
            mac[0] = 0x00u; mac[1] = 0x1Cu; mac[2] = 0x02u;
            mac[3] = fac[0]; mac[4] = fac[1]; mac[5] = fac[2];
            return;
        }
    }

    mac[0] = 0x00u; mac[1] = 0x1Cu; mac[2] = 0x02u;
    mac[3] = 0xBEu; mac[4] = 0xEFu; mac[5] = 0x99u;
}

void boot_main(void)
{
    if (BOARD_IS_G2())
        g_gpio_rst_mask = GPIO_ETH_RST_N;
    set_leds(LED_BLUE_BIT);

    // Wait for DRAM JEDEC initialization before accessing SDRAM
    while ((REG_SYS_STATUS & (1u << 1)) == 0u) {
    }

    dram_calibrate();
    spi_wakeup();

    uint8_t mac[6];
    load_mac_from_flash(mac);

    // Populate boot_info_t for downstream firmware
    volatile boot_info_t *bi = (volatile boot_info_t *)BOOT_INFO_UNCACHED;
    bi->magic   = BOOT_INFO_MAGIC;
    bi->version = BOOT_INFO_VERSION;
    for (uint32_t i = 0; i < 6u; i++)
        bi->mac[i] = mac[i];
    bi->mode     = 0u;
    bi->reserved = 0u;
    bi->ip       = 0u;
    bi->mask     = 0u;
    bi->gw       = 0u;
    bi->dns      = 0u;
    bi->crc32    = crc32_ieee((const uint8_t *)BOOT_INFO_UNCACHED, sizeof(boot_info_t) - 4u);

    // Read 32-byte PTFW header (G1: 0x0C0000, G2: 0x900000, G2c: 0x5B0000)
    ptfw_header_t hdr;
    uint8_t *hdr_bytes = (uint8_t *)&hdr;
    spi_read_buf(ptfw_flash_offset(), hdr_bytes, sizeof(hdr));

    if (hdr.magic != PTFW_MAGIC || hdr.version != PTFW_VERSION) {
        halt_error("HDR ERR\n");
    }

    if (crc32_ieee(hdr_bytes, sizeof(hdr) - 4u) != hdr.header_crc32) {
        halt_error("HDR ERR\n");
    }

    if (hdr.comp_size == 0u ||
        (sizeof(hdr) + hdr.comp_size) > ptfw_max_slot() ||
        hdr.uncomp_size == 0u ||
        hdr.uncomp_size > 0x00100000u ||
        (hdr.load_addr & 3u) != 0u ||
        hdr.load_addr < DRAM_CACHED_BASE ||
        hdr.load_addr > (DRAM_CACHED_BASE + 0x000FFFFCu) ||
        hdr.entry_addr < hdr.load_addr ||
        hdr.entry_addr >= (hdr.load_addr + hdr.uncomp_size)) {
        halt_error("HDR ERR\n");
    }

    uint8_t *dst = (uint8_t *)hdr.load_addr;
    spi_begin_read(ptfw_flash_offset() + sizeof(hdr));
    if (hdr.flags & PTFW_FLAG_LZ4) {
        int out_len = lz4_decompress_stream(spi_stream_byte, 0,
                                            hdr.comp_size, dst, hdr.uncomp_size);
        spi_end();
        if (out_len < 0 || (uint32_t)out_len != hdr.uncomp_size) {
            halt_error("LZ4 ERR\n");
        }
    } else {
        for (uint32_t i = 0; i < hdr.uncomp_size; i++) {
            dst[i] = spi_xfer8(0xFFu);
        }
        spi_end();
    }

    if (crc32_ieee(dst, hdr.uncomp_size) != hdr.payload_crc32) {
        halt_error("CRC ERR\n");
    }

    // Flush I-cache & D-cache before jumping into loaded image
    REG_CACHE_CTRL = CACHE_FLUSH_I | CACHE_FLUSH_D;
    __asm__ volatile ("fence.i");

    set_leds(LED_GREEN_BIT);
    uart_puts("BOOT OK\n");
    uart_flush();

    typedef void (*entry_fn_t)(void);
    entry_fn_t entry = (entry_fn_t)hdr.entry_addr;
    entry();

    halt_error("RET ERR\n");
}
