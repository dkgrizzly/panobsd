/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Linker script for M1 Verilator MMU/TLB/U-mode SoC verification payload (<= 8 KB BRAM + KSEG0 DDR2). */

ENTRY(_start)

MEMORY
{
    BOOT_RAM (rx)  : ORIGIN = 0x00000000, LENGTH = 4K
    KSEG0    (rwx) : ORIGIN = 0x80010000, LENGTH = 128K
}

SECTIONS
{
    .text.boot : {
        *(.text.boot)
        . = ALIGN(4);
    } > BOOT_RAM

    __kernel_lma = LOADADDR(.text);

    .text : AT(ALIGN(LOADADDR(.text.boot) + SIZEOF(.text.boot), 4)) {
        __kernel_vma_start = .;
        *(.text.trap)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > KSEG0

    .data : AT(ALIGN(LOADADDR(.text) + SIZEOF(.text), 4)) {
        *(.data .data.*)
        *(.sdata .sdata.*)
        . = ALIGN(4);
        __kernel_vma_end = .;
    } > KSEG0

    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > KSEG0

    __kseg0_stack_top = ORIGIN(KSEG0) + LENGTH(KSEG0);
}
