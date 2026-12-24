// SPDX-License-Identifier: GPL-3.0-or-later
// M2 Verification Kernel: Validates panobsd_bootinfo_t, Ramdisk, and KSEG0 Execution

#include "../panoboot/panoboot.h"

#define KSEG1_REG32(phys) (*(volatile uint32_t *)(uintptr_t)((phys) + 0xA0000000u))

#define UART_DATA_K1   KSEG1_REG32(0x10001010u)
#define UART_STAT_K1   KSEG1_REG32(0x10001014u)
#define SOFT_RST_K1    KSEG1_REG32(0x1000000Cu)
#define TIME_LO_K1     KSEG1_REG32(0x10000010u)

static void k_putc(char c)
{
    while (UART_STAT_K1 & 1u)
        ;
    UART_DATA_K1 = (uint32_t)(uint8_t)c;
}

static void k_puts(const char *s)
{
    while (*s) {
        if (*s == '\n')
            k_putc('\r');
        k_putc(*s++);
    }
}

static uint32_t k_crc32(const void *data, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0u; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static int k_contains(const char *hay, const char *needle)
{
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j])
            j++;
        if (!needle[j])
            return 1;
    }
    return 0;
}

void test_m2_kernel_main(uint32_t bootinfo_phys, uint32_t magic)
{
    if (bootinfo_phys != PANOBSD_BOOTINFO_ADDR || magic != PANOBSD_BOOTINFO_MAGIC) {
        k_puts("M2_KERNEL_FAIL: bad args\n");
        return;
    }

    // Access bootinfo through KSEG0 (phys 0x46FF0000 -> VA 0x86FF0000)
    const volatile panobsd_bootinfo_t *bi =
        (const volatile panobsd_bootinfo_t *)(uintptr_t)(bootinfo_phys + 0x40000000u);

    if (bi->magic != PANOBSD_BOOTINFO_MAGIC ||
        bi->version != PANOBSD_BOOTINFO_VERSION ||
        bi->size != sizeof(panobsd_bootinfo_t) ||
        bi->mem_base != 0x40000000u ||
        bi->mem_size != PANOBOOT_MEM_SIZE) {
        k_puts("M2_KERNEL_FAIL: header\n");
        return;
    }

    if (k_crc32((const void *)bi, (uint32_t)(sizeof(panobsd_bootinfo_t) - 4u)) != bi->crc32) {
        k_puts("M2_KERNEL_FAIL: crc32\n");
        return;
    }

#ifdef PANOBOOT_G1
    if (bi->fb_phys != PANOBOOT_FB_PHYS || bi->sys_id != 0x50560001u) {
        k_puts("M2_KERNEL_FAIL: g1 fields\n");
        return;
    }
    if (bi->ramdisk_size != 0u) {
        if (bi->ramdisk_phys != PANOBOOT_RAMDISK_ADDR || bi->ramdisk_size < 16u) {
            k_puts("M2_KERNEL_FAIL: ramdisk missing\n");
            return;
        }
        const volatile uint8_t *rd =
            (const volatile uint8_t *)(uintptr_t)(bi->ramdisk_phys + 0x40000000u);
        if (rd[0] != 'M' || rd[1] != 'D' || rd[2] != '0' || rd[3] != '!') {
            k_puts("M2_KERNEL_FAIL: ramdisk magic\n");
            return;
        }
    }
    k_puts("G1_BOOT_KERNEL_PASS\n");
#else
    if (bi->ramdisk_phys != PANOBOOT_RAMDISK_ADDR || bi->ramdisk_size < 16u) {
        k_puts("M2_KERNEL_FAIL: ramdisk missing\n");
        return;
    }

    const volatile uint8_t *rd =
        (const volatile uint8_t *)(uintptr_t)(bi->ramdisk_phys + 0x40000000u);
    if (rd[0] != 'M' || rd[1] != 'D' || rd[2] != '0' || rd[3] != '!') {
        k_puts("M2_KERNEL_FAIL: ramdisk magic\n");
        return;
    }

    k_puts("M2_KERNEL_BOOT_PASS\n");
#endif
    while ((UART_STAT_K1 & 2u) == 0u)
        ;

    char args[192];
    for (int i = 0; i < 192; i++)
        args[i] = bi->bootargs[i];
    args[191] = '\0';

    if (k_contains(args, "reboot_after_test")) {
        uint32_t t0 = TIME_LO_K1;
        while ((uint32_t)(TIME_LO_K1 - t0) < 50000u)
            ;
        SOFT_RST_K1 = 0x52535401u;
    }
}
