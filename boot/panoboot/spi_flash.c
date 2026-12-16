// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot M25P128 SPI Flash Driver with 256 KB Sector RMW Cache & Slot Protection

#include "spi_flash.h"
#include "panoboot.h"
#include "libc_min.h"

#ifdef SPI_FLASH_HOST_MOCK
extern uint8_t host_spi_xfer(uint8_t v);
extern void    host_spi_cs(int assert);

static uint8_t g_host_sc_buf[G2_FLASH_SECTOR_SIZE];
static inline uint8_t *sc_buf(void) { return g_host_sc_buf; }
static inline uint8_t flash_xfer8(uint8_t v) { return host_spi_xfer(v); }
static inline uint32_t flash_now_us(void) { return 0u; }
static inline void flash_delay_us(uint32_t us) { (void)us; }
static inline void flash_cs(int assert) { host_spi_cs(assert); }
#else
static inline uint8_t *sc_buf(void) { return (uint8_t *)(uintptr_t)PANOBOOT_SPIFS_CACHE_ADDR; }

static inline uint8_t flash_xfer8(uint8_t v)
{
    REG_SPI_TXRX = (uint32_t)v;
    while (REG_SPI_STATUS & SPI_BUSY)
        ;
    return (uint8_t)REG_SPI_TXRX;
}

static inline uint32_t flash_now_us(void)
{
    return REG_TIME_US_LO;
}

static inline void flash_delay_us(uint32_t us)
{
    uint32_t t0 = REG_TIME_US_LO;
    while ((REG_TIME_US_LO - t0) < us)
        ;
}

static inline void flash_cs(int assert)
{
    REG_SPI_CTRL = (1u << 8) | (assert ? SPI_CS_ASSERT : 0u);
    if (!assert)
        flash_delay_us(1u);
}
#endif

static int g_flash_woken = 0;

uint8_t spi_flash_wakeup(void)
{
    flash_cs(1);
    (void)flash_xfer8(0xFFu);
    flash_cs(0);
    flash_delay_us(10u);

    flash_cs(1);
    (void)flash_xfer8(0xABu);
    (void)flash_xfer8(0x00u);
    (void)flash_xfer8(0x00u);
    (void)flash_xfer8(0x00u);
    uint8_t sig = flash_xfer8(0xFFu);
    flash_cs(0);
    flash_delay_us(100u);
    g_flash_woken = 1;
    return sig;
}

void spi_flash_read(uint32_t addr, uint8_t *dst, uint32_t len)
{
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    flash_cs(1);
    (void)flash_xfer8(0x03u);
    (void)flash_xfer8((uint8_t)(addr >> 16));
    (void)flash_xfer8((uint8_t)(addr >> 8));
    (void)flash_xfer8((uint8_t)addr);
    for (uint32_t i = 0u; i < len; i++)
        dst[i] = flash_xfer8(0xFFu);
    flash_cs(0);
}

uint8_t spi_flash_rdsr(void)
{
    flash_cs(1);
    (void)flash_xfer8(0x05u);
    uint8_t sr = flash_xfer8(0xFFu);
    flash_cs(0);
    return sr;
}

uint32_t spi_flash_rdid(void)
{
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    flash_cs(1);
    (void)flash_xfer8(0x9Fu);
    uint8_t b0 = flash_xfer8(0xFFu);
    uint8_t b1 = flash_xfer8(0xFFu);
    uint8_t b2 = flash_xfer8(0xFFu);
    flash_cs(0);
    return ((uint32_t)b0 << 16) | ((uint32_t)b1 << 8) | b2;
}

uint32_t spi_flash_detect_bytes(uint32_t rdid)
{
    if (rdid == 0u || rdid == 0xFFFFFFu)
        return 0u;
    uint32_t cap = rdid & 0xFFu;
    if (cap >= 0x10u && cap <= 0x18u)
        return 1u << cap;
    return 0u;
}

const char *spi_flash_chip_name(uint32_t rdid)
{
    if (rdid == 0x202018u) return "Micron M25P128 (16 MB)";
    uint32_t cap = rdid & 0xFFu;
    if (cap == 0x18u) return "SPI NOR 128 Mbit (16 MB)";
    if (cap == 0x16u) return "SPI NOR 32 Mbit (4 MB)";
    if (cap == 0x14u) return "SPI NOR 8 Mbit (1 MB)";
    return "SPI NOR Flash";
}

static void flash_wren(void)
{
    flash_cs(1);
    (void)flash_xfer8(0x06u);
    flash_cs(0);
}

static int flash_wait_ready(uint32_t timeout_us)
{
    uint32_t t0 = flash_now_us();
    for (;;) {
        if ((spi_flash_rdsr() & 0x01u) == 0u)
            return 0;
        if ((flash_now_us() - t0) > timeout_us)
            return -1;
    }
}

static int flash_clear_bp(void)
{
    if ((spi_flash_rdsr() & 0x3Cu) == 0u)
        return 0;
    flash_wren();
    flash_cs(1);
    (void)flash_xfer8(0x01u);
    (void)flash_xfer8(0x00u);
    flash_cs(0);
    if (flash_wait_ready(50000u) != 0 || (spi_flash_rdsr() & 0x3Cu) != 0u)
        return -1;
    return 0;
}

static int flash_erase_sector_256k(uint32_t addr)
{
    flash_wren();
    flash_cs(1);
    (void)flash_xfer8(0xD8u);
    (void)flash_xfer8((uint8_t)(addr >> 16));
    (void)flash_xfer8((uint8_t)(addr >> 8));
    (void)flash_xfer8((uint8_t)addr);
    flash_cs(0);
    return flash_wait_ready(4000000u);
}

static int flash_program_page(uint32_t addr, const uint8_t *src, uint32_t len)
{
    flash_wren();
    flash_cs(1);
    (void)flash_xfer8(0x02u);
    (void)flash_xfer8((uint8_t)(addr >> 16));
    (void)flash_xfer8((uint8_t)(addr >> 8));
    (void)flash_xfer8((uint8_t)addr);
    for (uint32_t i = 0u; i < len; i++)
        (void)flash_xfer8(src[i]);
    flash_cs(0);
    return flash_wait_ready(50000u);
}

static int has_xilinx_sync(const uint8_t *data, uint32_t len)
{
    uint32_t lim = (len < 256u) ? len : 256u;
    for (uint32_t i = 0u; i + 4u <= lim; i++) {
        if (data[i] == 0xAAu && data[i + 1u] == 0x99u &&
            data[i + 2u] == 0x55u && data[i + 3u] == 0x66u)
            return 1;
    }
    return 0;
}

int spi_flash_is_slot_allowed(uint32_t sys_id, uint32_t flash_off, uint32_t len)
{
    if (len == 0u || flash_off > 0x01000000u || len > 0x01000000u || (flash_off + len) > 0x01000000u)
        return 0;
    if (sys_id == SYS_ID_G2) {
        if (flash_off == G2_GATEWARE_FLASH_OFFSET && len <= G2_GATEWARE_MAX_SLOT)
            return 1;
        if (flash_off == G2_PTFW_FLASH_OFFSET && len <= G2_PTFW_MAX_SLOT)
            return 1;
        return 0;
    }
    return 0;
}

int spi_flash_write_image(uint32_t flash_off, const uint8_t *data, uint32_t len)
{
    if (!data || len == 0u)
        return -1;
    if (!spi_flash_is_slot_allowed(SYS_ID_G2, flash_off, len))
        return -4;

    if (flash_off == G2_GATEWARE_FLASH_OFFSET) {
        if (len < 64u || !has_xilinx_sync(data, len))
            return -2;
    } else if (flash_off == G2_PTFW_FLASH_OFFSET) {
        if (len < (uint32_t)sizeof(ptfw_header_t) || len > G2_PTFW_MAX_SLOT)
            return -3;
        ptfw_header_t hdr;
        memcpy(&hdr, data, sizeof(hdr));
        if (hdr.magic != PTFW_MAGIC || hdr.version != PTFW_VERSION)
            return -3;
        if (pb_crc32(data, (uint32_t)(sizeof(hdr) - 4u)) != hdr.header_crc32)
            return -3;
        uint32_t dram_size = 0x08000000u;
        if (hdr.comp_size == 0u || ((uint32_t)sizeof(hdr) + hdr.comp_size) != len ||
            hdr.uncomp_size == 0u || hdr.uncomp_size > 0x00200000u ||
            (hdr.load_addr & 3u) != 0u || hdr.load_addr < DRAM_CACHED_BASE ||
            (hdr.load_addr - DRAM_CACHED_BASE) > (dram_size - hdr.uncomp_size) ||
            hdr.entry_addr < hdr.load_addr || hdr.entry_addr >= (hdr.load_addr + hdr.uncomp_size))
            return -3;
        if ((hdr.flags & PTFW_FLAG_LZ4) == 0u) {
            if (hdr.comp_size != hdr.uncomp_size ||
                pb_crc32(data + sizeof(hdr), hdr.uncomp_size) != hdr.payload_crc32)
                return -3;
        }
    } else {
        return -4;
    }

    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    uint32_t rdid = spi_flash_rdid();
    if (rdid == 0u || rdid == 0xFFFFFFu)
        return -5;
    if (flash_clear_bp() != 0)
        return -6;

    for (uint32_t sec = flash_off; sec < (flash_off + len); sec += G2_FLASH_SECTOR_SIZE) {
        if (flash_erase_sector_256k(sec) != 0)
            return -7;
    }

    uint32_t off = 0u;
    while (off < len) {
        uint32_t addr = flash_off + off;
        uint32_t page_rem = 256u - (addr & 0xFFu);
        uint32_t chunk = len - off;
        if (chunk > page_rem)
            chunk = page_rem;
        if (flash_program_page(addr, data + off, chunk) != 0)
            return -8;
        off += chunk;
    }

    uint8_t rbuf[256];
    off = 0u;
    while (off < len) {
        uint32_t chunk = len - off;
        if (chunk > sizeof(rbuf))
            chunk = (uint32_t)sizeof(rbuf);
        spi_flash_read(flash_off + off, rbuf, chunk);
        if (memcmp(rbuf, data + off, chunk) != 0)
            return -9;
        off += chunk;
    }
    return 0;
}

static uint8_t  g_sc_valid       = 0u;
static uint8_t  g_sc_dirty       = 0u;
static uint8_t  g_sc_needs_erase = 0u;
static uint32_t g_sc_sec_off     = 0u;
static uint8_t  g_sc_pg_dirty[128];

static int sc_page_has_non_ff(const uint8_t *p)
{
    for (uint32_t i = 0u; i < 256u; i++) {
        if (p[i] != 0xFFu)
            return 1;
    }
    return 0;
}

static int spifs_ensure_ready(void)
{
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    uint32_t min_end = G2_SPIFS_FLASH_OFFSET + G2_SPIFS_FLASH_SIZE + G2_FLASH_SECTOR_SIZE;
    if (spi_flash_detect_bytes(spi_flash_rdid()) < min_end)
        return -1;
    return flash_clear_bp();
}

static int sc_flush(void)
{
    if (!g_sc_valid || !g_sc_dirty)
        return 0;
    if ((g_sc_sec_off + G2_FLASH_SECTOR_SIZE) > G2_SPIFS_FLASH_SIZE)
        return -4;
    if (spifs_ensure_ready() != 0)
        return -2;

    uint32_t phys_base = G2_SPIFS_FLASH_OFFSET + g_sc_sec_off;
    uint8_t *buf = sc_buf();
    uint32_t npages = G2_FLASH_SECTOR_SIZE >> 8;

    if (g_sc_needs_erase) {
        if (flash_erase_sector_256k(phys_base) != 0)
            return -5;
        for (uint32_t pg = 0u; pg < npages; pg++) {
            const uint8_t *p = buf + (pg << 8);
            if (sc_page_has_non_ff(p)) {
                if (flash_program_page(phys_base + (pg << 8), p, 256u) != 0)
                    return -3;
            }
        }
    } else {
        for (uint32_t pg = 0u; pg < npages; pg++) {
            if ((g_sc_pg_dirty[pg >> 3] & (uint8_t)(1u << (pg & 7u))) != 0u) {
                if (flash_program_page(phys_base + (pg << 8), buf + (pg << 8), 256u) != 0)
                    return -3;
            }
        }
    }

    g_sc_dirty       = 0u;
    g_sc_needs_erase = 0u;
    memset(g_sc_pg_dirty, 0, sizeof(g_sc_pg_dirty));
    return 0;
}

static int sc_load(uint32_t sec_off)
{
    if (g_sc_valid && g_sc_sec_off == sec_off)
        return 0;
    if (g_sc_valid && g_sc_dirty) {
        int rc = sc_flush();
        if (rc != 0)
            return rc;
    }
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    uint32_t min_end = G2_SPIFS_FLASH_OFFSET + G2_SPIFS_FLASH_SIZE + G2_FLASH_SECTOR_SIZE;
    if (spi_flash_detect_bytes(spi_flash_rdid()) < min_end)
        return -2;

    spi_flash_read(G2_SPIFS_FLASH_OFFSET + sec_off, sc_buf(), G2_FLASH_SECTOR_SIZE);
    g_sc_valid       = 1u;
    g_sc_dirty       = 0u;
    g_sc_needs_erase = 0u;
    g_sc_sec_off     = sec_off;
    memset(g_sc_pg_dirty, 0, sizeof(g_sc_pg_dirty));
    return 0;
}

void spi_flash_region_reset_cache(void)
{
    g_sc_valid       = 0u;
    g_sc_dirty       = 0u;
    g_sc_needs_erase = 0u;
    g_sc_sec_off     = 0u;
    memset(g_sc_pg_dirty, 0, sizeof(g_sc_pg_dirty));
}

int spi_flash_region_sync(void)
{
    return sc_flush();
}

int spi_flash_region_read(uint32_t off, void *dst, uint32_t len)
{
    if (!dst || off > G2_SPIFS_FLASH_SIZE || len > (G2_SPIFS_FLASH_SIZE - off))
        return -1;
    if (len == 0u)
        return 0;
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    uint32_t min_end = G2_SPIFS_FLASH_OFFSET + G2_SPIFS_FLASH_SIZE + G2_FLASH_SECTOR_SIZE;
    if (spi_flash_detect_bytes(spi_flash_rdid()) < min_end)
        return -2;

    uint8_t *out = (uint8_t *)dst;
    uint32_t done = 0u;
    while (done < len) {
        uint32_t cur = off + done;
        uint32_t sec_off = cur & ~(G2_FLASH_SECTOR_SIZE - 1u);
        uint32_t in_sec = cur - sec_off;
        uint32_t chunk = G2_FLASH_SECTOR_SIZE - in_sec;
        if (chunk > (len - done))
            chunk = len - done;
        if (g_sc_valid && g_sc_sec_off == sec_off)
            memcpy(out + done, sc_buf() + in_sec, chunk);
        else
            spi_flash_read(G2_SPIFS_FLASH_OFFSET + cur, out + done, chunk);
        done += chunk;
    }
    return 0;
}

int spi_flash_region_prog(uint32_t off, const void *src, uint32_t len)
{
    if (!src || off > G2_SPIFS_FLASH_SIZE || len > (G2_SPIFS_FLASH_SIZE - off))
        return -1;
    if (len == 0u)
        return 0;

    const uint8_t *p = (const uint8_t *)src;
    uint32_t done = 0u;
    while (done < len) {
        uint32_t cur = off + done;
        uint32_t sec_off = cur & ~(G2_FLASH_SECTOR_SIZE - 1u);
        uint32_t in_sec = cur - sec_off;
        uint32_t chunk = G2_FLASH_SECTOR_SIZE - in_sec;
        if (chunk > (len - done))
            chunk = len - done;
        if (sc_load(sec_off) != 0)
            return -2;
        uint8_t *sb = sc_buf();
        for (uint32_t i = 0u; i < chunk; i++) {
            uint32_t pos = in_sec + i;
            uint8_t old_v = sb[pos];
            uint8_t new_v = p[done + i];
            if (old_v != new_v) {
                if ((old_v & new_v) != new_v)
                    g_sc_needs_erase = 1u;
                sb[pos] = new_v;
                uint32_t pg = pos >> 8;
                g_sc_pg_dirty[pg >> 3] |= (uint8_t)(1u << (pg & 7u));
                g_sc_dirty = 1u;
            }
        }
        done += chunk;
    }
    return 0;
}

int spi_flash_region_erase_4k(uint32_t off)
{
    if ((off & (SPIFS_SECTOR_SIZE - 1u)) != 0u || off >= G2_SPIFS_FLASH_SIZE)
        return -1;

    uint32_t sec_off = off & ~(G2_FLASH_SECTOR_SIZE - 1u);
    uint32_t in_sec = off - sec_off;
    if (sc_load(sec_off) != 0)
        return -2;
    uint8_t *sb = sc_buf() + in_sec;
    int any_non_ff = 0;
    for (uint32_t i = 0u; i < SPIFS_SECTOR_SIZE; i++) {
        if (sb[i] != 0xFFu) {
            any_non_ff = 1;
            sb[i] = 0xFFu;
        }
    }
    if (any_non_ff) {
        g_sc_dirty       = 1u;
        g_sc_needs_erase = 1u;
    }
    return 0;
}

int spi_flash_ptcf_read_raw(uint8_t *dst, uint32_t len)
{
    if (!dst || len == 0u || len > SPI_FLASH_PTCF_MAX_BYTES)
        return -1;
    spi_flash_read(G2_PTCF_FLASH_OFFSET, dst, len);
    return 0;
}

int spi_flash_ptcf_write_sync(const uint8_t *data, uint32_t len)
{
    if (!data || len == 0u || len > SPI_FLASH_PTCF_MAX_BYTES)
        return -1;
    if (!g_flash_woken)
        (void)spi_flash_wakeup();
    if (flash_clear_bp() != 0)
        return -6;
    if (flash_erase_sector_256k(G2_PTCF_FLASH_OFFSET) != 0)
        return -2;

    uint32_t done = 0u;
    while (done < len) {
        uint32_t cur = G2_PTCF_FLASH_OFFSET + done;
        uint32_t page_rem = 256u - (cur & 0xFFu);
        uint32_t chunk = len - done;
        if (chunk > page_rem)
            chunk = page_rem;
        if (flash_program_page(cur, data + done, chunk) != 0)
            return -3;
        done += chunk;
    }

    uint8_t rb[64];
    uint32_t pos = 0u;
    while (pos < len) {
        uint32_t chunk = len - pos;
        if (chunk > (uint32_t)sizeof(rb))
            chunk = (uint32_t)sizeof(rb);
        spi_flash_read(G2_PTCF_FLASH_OFFSET + pos, rb, chunk);
        if (memcmp(rb, data + pos, chunk) != 0)
            return -5;
        pos += chunk;
    }
    return 0;
}
