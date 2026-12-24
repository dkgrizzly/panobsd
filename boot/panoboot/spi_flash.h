// SPDX-License-Identifier: GPL-3.0-or-later
// PanoBoot SPI Flash Driver & G2B Protected Sector Engine

#ifndef PANOBOOT_SPI_FLASH_H
#define PANOBOOT_SPI_FLASH_H

#include <stdint.h>
#include "../rom/panovnc_regs.h"

#define G2_SPIFS_FLASH_OFFSET           0x980000u
#define G2_SPIFS_FLASH_SIZE             0x640000u
#define SPIFS_SECTOR_SIZE               4096u
#define SPI_FLASH_PTCF_MAX_BYTES        2048u
#define SPI_FLASH_BOOTCFG_MAGIC         0x47434250u /* "PBCG" */
#define SPI_FLASH_BOOTCFG_VERSION       1u
#define SPI_FLASH_BOOTCFG_OFFSET_IN_SEC 0x1000u
#define SPI_FLASH_BOOTCFG_MAX_TEXT      2048u

void        spi_flash_read(uint32_t addr, uint8_t *dst, uint32_t len);
uint8_t     spi_flash_wakeup(void);
uint32_t    spi_flash_rdid(void);
uint8_t     spi_flash_rdsr(void);
uint32_t    spi_flash_detect_bytes(uint32_t rdid);
const char *spi_flash_chip_name(uint32_t rdid);
int         spi_flash_is_slot_allowed(uint32_t sys_id, uint32_t flash_off, uint32_t len);
int         spi_flash_write_image(uint32_t flash_off, const uint8_t *data, uint32_t len);

int         spi_flash_region_read(uint32_t off, void *dst, uint32_t len);
int         spi_flash_region_prog(uint32_t off, const void *src, uint32_t len);
int         spi_flash_region_erase_4k(uint32_t off);
int         spi_flash_region_sync(void);
void        spi_flash_region_reset_cache(void);

int         spi_flash_ptcf_read_raw(uint8_t *dst, uint32_t len);
int         spi_flash_ptcf_write_sync(const uint8_t *data, uint32_t len);
int         spi_flash_bootcfg_read(char *dst, uint32_t cap, uint32_t *out_len);
int         spi_flash_bootcfg_write(const char *text, uint32_t len);

#endif
