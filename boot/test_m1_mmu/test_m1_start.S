/* SPDX-License-Identifier: GPL-3.0-or-later */
/* M1 Verilator MMU/TLB/A/B startup trampoline and trap/U-mode helpers. */

    .section .text.boot, "ax"
    .global _start
_start:
    /* Wait until DDR2 mem_init_done (SYS_STATUS bit 1 @ 0x1000_0004) */
    li      t0, 0x10000004
1:
    lw      t1, 0(t0)
    andi    t1, t1, 2
    beqz    t1, 1b

    /* Copy kernel text+rodata+data from Boot SRAM LMA to PA 0x4001_0000 */
    la      t0, __kernel_lma
    li      t1, 0x40010000
    la      t2, __kernel_vma_end
    la      t3, __kernel_vma_start
    sub     t2, t2, t3
    add     t2, t1, t2
2:
    bgeu    t1, t2, 3f
    lw      t4, 0(t0)
    sw      t4, 0(t1)
    addi    t0, t0, 4
    addi    t1, t1, 4
    j       2b
3:
    /* Clear BSS in PA space (PA = (VMA - 0x8001_0000) + 0x4001_0000) */
    la      t0, __bss_start
    la      t1, __bss_end
    li      t2, 0xC0000000 /* -0x4000_0000 mod 2^32 */
    add     t0, t0, t2
    add     t1, t1, t2
4:
    bgeu    t0, t1, 5f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       4b
5:
    /* Flush I-cache & D-cache before enabling MMU */
    li      t0, 0x10000008
    li      t1, 3
    sw      t1, 0(t0)
    fence   iorw, iorw
    fence.i

    /* Identity-map Boot ROM page 0 (0x0000_0000 -> 0x0000_0000, C|X|R|V) in wired slot 0
     * so EXCEPT_REFETCH on csrw MTLB_CTRL=1 continues smoothly to jr t0 (KSEG0). */
    csrw    0x7c0, zero         /* MTLB_INDEX = 0 */
    csrw    0x7c3, zero         /* MTLB_ENTRYHI = 0 */
    li      t0, 0xA9            /* C(0x80)|X(0x20)|R(0x08)|V(0x01) */
    csrw    0x7c4, t0           /* MTLB_ENTRYLO */
    li      t0, 1
    csrw    0x7c5, t0           /* MTLB_CMD = TLBWI */

    la      sp, __kseg0_stack_top
    la      t0, m1_main
    csrwi   0x7c6, 1            /* MTLB_CTRL.EN = 1 -> triggers refetch in slot 0 */
    jr      t0                  /* enter KSEG0 at 0x8001_xxxx */

    .section .text.trap, "ax"
    .align 4
    .global m1_trap_vector
m1_trap_vector:
    /* Preserve a0..a7, t0..t6, ra on KSEG0 trap stack (mscratch holds sp_kseg0 during U-mode) */
    csrrw   sp, mscratch, sp
    bnez    sp, 1f
    csrr    sp, mscratch        /* already in M-mode: restore M sp (leave mscratch=M sp for save below) */
1:
    addi    sp, sp, -80
    sw      ra,  0(sp)
    sw      t0,  4(sp)
    sw      t1,  8(sp)
    sw      t2, 12(sp)
    sw      t3, 16(sp)
    sw      t4, 20(sp)
    sw      t5, 24(sp)
    sw      t6, 28(sp)
    sw      a0, 32(sp)
    sw      a1, 36(sp)
    sw      a2, 40(sp)
    sw      a3, 44(sp)
    sw      a4, 48(sp)
    sw      a5, 52(sp)
    sw      a6, 56(sp)
    sw      a7, 60(sp)
    csrr    t0, mscratch
    sw      t0, 64(sp)
    /* Zero mscratch while inside M-mode handler */
    csrw    mscratch, zero

    mv      a0, sp
    call    m1_trap_handler

    /* If a0 != 0, switch back to saved user mode context; here trap handler returns new a0 in reg frame */
    /* If returning to U-mode (MPP == 0), set mscratch to sp + 80 */
    csrr    t0, mstatus
    li      t1, 0x1800
    and     t0, t0, t1
    bnez    t0, 2f
    addi    t2, sp, 80
    csrw    mscratch, t2
2:
    lw      ra,  0(sp)
    lw      t0,  4(sp)
    lw      t1,  8(sp)
    lw      t2, 12(sp)
    lw      t3, 16(sp)
    lw      t4, 20(sp)
    lw      t5, 24(sp)
    lw      t6, 28(sp)
    lw      a0, 32(sp)
    lw      a1, 36(sp)
    lw      a2, 40(sp)
    lw      a3, 44(sp)
    lw      a4, 48(sp)
    lw      a5, 52(sp)
    lw      a6, 56(sp)
    lw      a7, 60(sp)
    lw      sp, 64(sp)
    mret

    /* Enter U-mode at entry(a0=arg, a1=user_pc, a2=user_sp, a3=ctx_save_ptr) */
    .global m1_enter_umode
m1_enter_umode:
    addi    sp, sp, -48
    sw      ra,  0(sp)
    sw      s0,  4(sp)
    sw      s1,  8(sp)
    sw      s2, 12(sp)
    sw      s3, 16(sp)
    sw      s4, 20(sp)
    sw      s5, 24(sp)
    sw      s6, 28(sp)
    sw      s7, 32(sp)
    sw      sp, 0(a3)           /* save kernel sp for ECALL return */

    csrw    mscratch, sp        /* trap stack when U-mode traps */
    csrw    mepc, a1
    li      t0, 0x1800          /* clear MPP bits -> U-mode (0) */
    csrc    mstatus, t0
    mv      sp, a2
    mret                        /* a0 holds arg */

    .global m1_umode_return_trampoline
m1_umode_return_trampoline:
    /* Called with a0=ret_val, a1=saved kernel sp */
    mv      sp, a1
    csrw    mscratch, zero
    lw      ra,  0(sp)
    lw      s0,  4(sp)
    lw      s1,  8(sp)
    lw      s2, 12(sp)
    lw      s3, 16(sp)
    lw      s4, 20(sp)
    lw      s5, 24(sp)
    lw      s6, 28(sp)
    lw      s7, 32(sp)
    addi    sp, sp, 48
    ret

    /* Position-independent U-mode payload routines copied to user pages */
    .align 2
    .global u_code_basic_start
    .global u_code_basic_end
u_code_basic_start:
    /* a0 points to user data page VA 0x0002_0000:
     * load word [0], increment, store to [4], then ECALL(a7=42) */
    lw      t0, 0(a0)
    addi    t0, t0, 5
    sw      t0, 4(a0)
    mv      a0, t0
    li      a7, 42
    ecall
u_code_basic_end:

    .align 2
    .global u_code_fault_seg_start
    .global u_code_fault_seg_end
u_code_fault_seg_start:
    /* Try reading KSEG0 (0x8000_0000) from U-mode -> load page fault (REASON_SEG), skipped by handler */
    li      t0, 0x80000000
    lw      t1, 0(t0)
    /* Try reading MTLB_CTRL (0x7C6) from U-mode -> illegal instr, skipped by handler */
    csrr    t2, 0x7c6
    li      a0, 0xCAFE
    li      a7, 99
    ecall
u_code_fault_seg_end:
