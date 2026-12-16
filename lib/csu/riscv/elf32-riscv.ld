/*
 * PanoBSD RV32 Userland Linker Script
 * Emits 2 PT_LOAD segments aligned to 4096-byte page boundaries for kern_exec.c.
 */
OUTPUT_ARCH(riscv)
ENTRY(__start)

PHDRS
{
    text PT_LOAD FLAGS(5); /* PF_R | PF_X */
    data PT_LOAD FLAGS(6); /* PF_R | PF_W */
}

SECTIONS
{
    . = 0x00400000;

    .text :
    {
        *(.text .stub .text.*)
        *(.rodata .rodata.* .srodata .srodata.*)
        . = ALIGN(4096);
        PROVIDE(_etext = .);
        PROVIDE(etext = .);
    } :text

    . = ALIGN(4096);

    .data :
    {
        PROVIDE(_data = .);
        *(.data .data.*)
        PROVIDE(__global_pointer$ = . + 0x800);
        *(.sdata .sdata.*)
        *(.eh_frame)
        BYTE(0);
        . = ALIGN(4096);
        PROVIDE(_edata = .);
        PROVIDE(edata = .);
    } :data

    .bss :
    {
        . = ALIGN(4);
        __bss_start = .;
        *(.sbss .sbss.* .gnu.linkonce.sb.*)
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        PROVIDE(_end = .);
        PROVIDE(end = .);
    } :data

    /DISCARD/ :
    {
        *(.comment)
        *(.note.*)
        *(.riscv.attributes)
    }
}
