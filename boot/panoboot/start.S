// SPDX-License-Identifier: GPL-3.0-or-later
// Stage-2 PanoBoot Reset Startup & Kernel Handoff Trampoline

    .section .text.start, "ax"
    .global _start
    .global panoboot_jump_kernel

    .option push
    .option norelax
#ifdef PANOBOOT_G1
#define PB_RELOC_ADDR 0x41E00000
#define PB_STACK_TOP  0x41DFFFE0
#else
#define PB_RELOC_ADDR 0x46E00000
#define PB_STACK_TOP  0x46DFFFE0
#endif

_start:
    auipc   t0, 0                   // Runtime address of _start (0x40000000 or PB_RELOC_ADDR)
    li      t1, PB_RELOC_ADDR
    beq     t0, t1, _at_target

    lui     t2, %hi(__image_end)
    addi    t2, t2, %lo(__image_end)
1:
    bgeu    t1, t2, 2f
    lw      t3, 0(t0)
    sw      t3, 0(t1)
    addi    t0, t0, 4
    addi    t1, t1, 4
    j       1b
2:
    li      t0, 0x10000008          // REG_CACHE_CTRL
    li      t1, 3                   // CACHE_FLUSH_I | CACHE_FLUSH_D
    sw      t1, 0(t0)
    fence   iorw, iorw
    fence.i

    lui     t0, %hi(_at_target)
    addi    t0, t0, %lo(_at_target)
    jr      t0
    .option pop

_at_target:
    li      sp, PB_STACK_TOP
    csrw    mie, zero
    csrci   mstatus, 0x8
    csrw    0x7C6, zero             // Ensure MTLB_CTRL.EN = 0

    la      t0, __bss_start
    la      t1, __bss_end
1:
    bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    call    panoboot_main

3:
    j       3b

// void panoboot_jump_kernel(uint32_t entry_phys, uint32_t bootinfo_phys, uint32_t magic)
// a0 = entry_phys, a1 = bootinfo_phys, a2 = magic
panoboot_jump_kernel:
    csrw    mie, zero
    csrci   mstatus, 0x8
    li      t0, 0x10000008          // REG_CACHE_CTRL
    li      t1, 3                   // CACHE_FLUSH_I | CACHE_FLUSH_D
    sw      t1, 0(t0)
    fence   iorw, iorw
    fence.i
    csrw    0x7C6, zero             // Ensure MTLB_CTRL.EN = 0 on handoff
    mv      t2, a0                  // entry_phys
    mv      a0, a1                  // bootinfo_phys
    mv      a1, a2                  // PANOBSD_BOOTINFO_MAGIC
    jr      t2
