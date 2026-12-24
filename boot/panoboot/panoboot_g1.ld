/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Linker Script for Stage-2 PanoBoot in G1 LPDDR (0x41E0_0000 .. 0x41EF_FFFF) */

OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x41E00000, LENGTH = 0x00100000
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
    __image_size = __image_end - 0x41E00000;

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > RAM
}
