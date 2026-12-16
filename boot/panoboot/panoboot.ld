/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Linker Script for Stage-2 PanoBoot in G2B DDR2 (0x46E0_0000 .. 0x46FE_FFFF) */

OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x46E00000, LENGTH = 0x001F0000
}

SECTIONS
{
    .text : {
        *(.text.start)
        *(.text*)
    } > RAM

    .rodata : ALIGN(4) {
        *(.rodata*)
        *(.srodata*)
    } > RAM

    .data : ALIGN(4) {
        *(.data*)
        *(.sdata*)
        . = ALIGN(4);
    } > RAM

    __image_end = .;
    __image_size = __image_end - 0x46E00000;

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM
}
