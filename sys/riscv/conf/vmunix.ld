/*
 * PanoBSD RV32 kernel linker script
 * VMA in KSEG0 (0x80000000), LMA in physical DDR2 (0x40000000).
 * Emits 2 PT_LOAD segments matching SPEC-003.
 */
OUTPUT_ARCH(riscv)
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5); /* PF_R | PF_X */
    data PT_LOAD FLAGS(6); /* PF_R | PF_W */
}

SECTIONS
{
    . = 0x80000000;

    .text : AT(0x40000000)
    {
        *(.text.boot)
        *(.text .text.*)
        *(.rodata .rodata.* .srodata .srodata.*)
        . = ALIGN(4);
        _etext = .;
    } :text

    . = ALIGN(4096);

    .data : AT(LOADADDR(.text) + ALIGN(SIZEOF(.text), 4096))
    {
        _data = .;
        *(.data .data.*)
        PROVIDE(__global_pointer$ = . + 0x800);
        *(.sdata .sdata.*)
        . = ALIGN(4);
        _edata = .;
    } :data

    .bss :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.sbss .sbss.* COMMON)
        *(.bss .bss.*)
        . = ALIGN(4);
        _end = .;
    } :data

    /DISCARD/ :
    {
        *(.comment)
        *(.note.*)
        *(.riscv.attributes)
    }
}
