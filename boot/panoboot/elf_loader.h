// SPDX-License-Identifier: GPL-3.0-or-later
// ELF32 RISC-V Loader with MIPS-Style KSEG0/KSEG1 -> Physical Translation

#ifndef PANOBOOT_ELF_LOADER_H
#define PANOBOOT_ELF_LOADER_H

#include <stdint.h>

typedef struct {
    uint32_t entry_phys;
    uint32_t kernel_phys_base;
    uint32_t kernel_phys_end;
    uint32_t ph_loaded;
} elf_load_result_t;

// Maps KSEG0/KSEG1 virtual/LMA addresses into physical G2B DDR2 (0x4000_0000..0x47FF_FFFF).
uint32_t elf32_va_to_phys(uint32_t addr);

// Validates and loads ET_EXEC EM_RISCV ELF32 image into [mem_base, mem_limit).
// Pass host_ram_base == NULL on target hardware, or host buffer backing mem_base on host tests.
int elf32_load(const uint8_t *buf, uint32_t len,
               uint32_t mem_base, uint32_t mem_limit,
               elf_load_result_t *out, uint8_t *host_ram_base);

#endif
