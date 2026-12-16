// SPDX-License-Identifier: GPL-3.0-or-later
// ELF32 RISC-V Loader with KSEG0/KSEG1 -> DDR2 Physical Mapping

#include "elf_loader.h"
#include "libc_min.h"

#define EI_NIDENT     16u
#define ELF_MAGIC0    0x7Fu
#define ELF_MAGIC1    'E'
#define ELF_MAGIC2    'L'
#define ELF_MAGIC3    'F'
#define ELFCLASS32    1u
#define ELFDATA2LSB   1u
#define ET_EXEC       2u
#define EM_RISCV      243u
#define PT_LOAD       1u

typedef struct {
    uint8_t  e_ident[EI_NIDENT];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} elf32_ehdr_t;

typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} elf32_phdr_t;

static uint16_t rd16le(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t rd32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t elf32_va_to_phys(uint32_t addr)
{
    if (addr >= 0x80000000u && addr <= 0x87FFFFFFu)
        return 0x40000000u + (addr - 0x80000000u);
    if (addr >= 0xA0000000u && addr <= 0xA7FFFFFFu)
        return 0x40000000u + (addr - 0xA0000000u);
    return addr;
}

int elf32_load(const uint8_t *buf, uint32_t len,
               uint32_t mem_base, uint32_t mem_limit,
               elf_load_result_t *out, uint8_t *host_ram_base)
{
    if (!buf || !out || len < sizeof(elf32_ehdr_t) || mem_limit <= mem_base)
        return -1;

    if (buf[0] != ELF_MAGIC0 || buf[1] != ELF_MAGIC1 ||
        buf[2] != ELF_MAGIC2 || buf[3] != ELF_MAGIC3)
        return -2;
    if (buf[4] != ELFCLASS32 || buf[5] != ELFDATA2LSB)
        return -3;

    uint16_t e_type      = rd16le(buf + 16);
    uint16_t e_machine   = rd16le(buf + 18);
    uint32_t e_version   = rd32le(buf + 20);
    uint32_t e_entry     = rd32le(buf + 24);
    uint32_t e_phoff     = rd32le(buf + 28);
    uint16_t e_phentsize = rd16le(buf + 42);
    uint16_t e_phnum     = rd16le(buf + 44);

    if (e_type != ET_EXEC || e_machine != EM_RISCV || e_version != 1u)
        return -4;
    if (e_phnum == 0u || e_phentsize < sizeof(elf32_phdr_t))
        return -5;
    if (e_phoff > len || (uint32_t)e_phnum > ((len - e_phoff) / e_phentsize))
        return -6;

    uint32_t min_paddr = 0xFFFFFFFFu;
    uint32_t max_pend  = 0u;
    uint32_t loaded    = 0u;

    // Validate all PT_LOAD segments before writing memory
    for (uint16_t i = 0u; i < e_phnum; i++) {
        const uint8_t *ph = buf + e_phoff + (uint32_t)i * e_phentsize;
        uint32_t p_type   = rd32le(ph + 0);
        if (p_type != PT_LOAD)
            continue;
        uint32_t p_offset = rd32le(ph + 4);
        uint32_t p_vaddr  = rd32le(ph + 8);
        uint32_t p_paddr  = rd32le(ph + 12);
        uint32_t p_filesz = rd32le(ph + 16);
        uint32_t p_memsz  = rd32le(ph + 20);

        if (p_filesz > p_memsz)
            return -7;
        if (p_offset > len || p_filesz > (len - p_offset))
            return -8;
        if (p_memsz == 0u)
            continue;

        uint32_t phys = elf32_va_to_phys(p_paddr ? p_paddr : p_vaddr);
        if (phys < mem_base || phys >= mem_limit || p_memsz > (mem_limit - phys))
            return -9;

        uint32_t pend = phys + p_memsz;
        if (phys < min_paddr)
            min_paddr = phys;
        if (pend > max_pend)
            max_pend = pend;
        loaded++;
    }

    if (loaded == 0u)
        return -10;

    uint32_t entry_phys = elf32_va_to_phys(e_entry);
    if (entry_phys < mem_base || entry_phys >= mem_limit)
        return -11;

    // Perform actual copies & BSS zeroes
    for (uint16_t i = 0u; i < e_phnum; i++) {
        const uint8_t *ph = buf + e_phoff + (uint32_t)i * e_phentsize;
        uint32_t p_type   = rd32le(ph + 0);
        if (p_type != PT_LOAD)
            continue;
        uint32_t p_offset = rd32le(ph + 4);
        uint32_t p_vaddr  = rd32le(ph + 8);
        uint32_t p_paddr  = rd32le(ph + 12);
        uint32_t p_filesz = rd32le(ph + 16);
        uint32_t p_memsz  = rd32le(ph + 20);
        if (p_memsz == 0u)
            continue;

        uint32_t phys = elf32_va_to_phys(p_paddr ? p_paddr : p_vaddr);
        uint8_t *dst  = host_ram_base ? (host_ram_base + (phys - mem_base))
                                      : (uint8_t *)(uintptr_t)phys;
        if (p_filesz > 0u)
            memcpy(dst, buf + p_offset, p_filesz);
        if (p_memsz > p_filesz)
            memset(dst + p_filesz, 0, p_memsz - p_filesz);
    }

    out->entry_phys       = entry_phys;
    out->kernel_phys_base = min_paddr;
    out->kernel_phys_end  = (max_pend + 4095u) & ~4095u;
    out->ph_loaded        = loaded;
    return 0;
}
