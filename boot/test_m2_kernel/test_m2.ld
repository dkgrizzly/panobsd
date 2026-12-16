/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Linker Script for M2 KSEG0 Test Kernel (Linked at 0x8000_0000, LMA 0x4000_0000) */

OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
    KSEG0 (rwx) : ORIGIN = 0x80000000, LENGTH = 0x00400000
}

SECTIONS
{
    .text : AT(0x40000000) {
        *(.text.start)
        *(.text*)
    } > KSEG0

    .rodata : AT(0x40000000 + (ADDR(.rodata) - 0x80000000)) ALIGN(4) {
        *(.rodata*)
        *(.srodata*)
    } > KSEG0

    .data : AT(0x40000000 + (ADDR(.data) - 0x80000000)) ALIGN(4) {
        *(.data*)
        *(.sdata*)
    } > KSEG0

    .bss (NOLOAD) : ALIGN(4) {
        __bss_start = .;
        *(.bss*)
        *(.sbss*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end = .;
    } > KSEG0
}
