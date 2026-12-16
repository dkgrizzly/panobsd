// SPDX-License-Identifier: GPL-3.0-or-later
// M2 Test Kernel Entry: Enables KSEG0/KSEG1 MMU, Clears BSS, Calls C Validator

    .section .text.start, "ax"
    .global _start

_start:
    // Entered at physical 0x4000_0000 with MTLB_CTRL.EN = 0, a0 = bootinfo_phys, a1 = magic.
    // Identity-map physical page 0x4000_0000 in TLB slot 0 so EXCEPT_REFETCH on csrw MTLB_CTRL=1
    // continues seamlessly through `jr t1` into KSEG0 (0x8000_xxxx).
    csrw    0x7C0, zero             // MTLB_INDEX = 0
    li      t0, 0x40000000
    csrw    0x7C3, t0               // MTLB_ENTRYHI = 0x4000_0000 (VPN=0x40000, ASID=0)
    li      t0, 0x400000A9          // PFN=0x40000 | C(0x80) | X(0x20) | R(0x08) | V(0x01)
    csrw    0x7C4, t0               // MTLB_ENTRYLO
    li      t0, 1
    csrw    0x7C5, t0               // MTLB_CMD = TLBWI

    la      t1, _kseg0_entry
    li      t2, 0x40000000
    add     t1, t1, t2
    csrwi   0x7C6, 1                // MTLB_CTRL.EN = 1 -> refetch at slot 0, then jr into KSEG0
    jr      t1

_kseg0_entry:
    // Flush temporary slot-0 identity mapping now that PC is in KSEG0
    csrw    0x7C0, zero
    csrw    0x7C4, zero
    li      t0, 1
    csrw    0x7C5, t0               // TLBWI invalid entry 0
    fence.i

    li      sp, 0x80200000
    la      t0, __bss_start
    la      t1, __bss_end
1:
    bgeu    t0, t1, 2f
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       1b
2:
    call    test_m2_kernel_main
3:
    j       3b
