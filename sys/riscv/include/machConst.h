/*
 * Copyright (c) 1992, 1993
 *      The Regents of the University of California.  All rights reserved.
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the University nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 */

#ifndef _RISCV_MACHCONST_H_
#define _RISCV_MACHCONST_H_

/*
 * MIPS-style Virtual Segments (SPEC-001)
 */
#define USEG_BASE               0x00000000u
#define USEG_END                0x80000000u
#define KSEG0_BASE              0x80000000u
#define KSEG0_END               0x88000000u
#define KSEG1_MEM_BASE          0xA0000000u
#define KSEG1_MEM_END           0xA8000000u
#define KSEG1_IO_BASE           0xB0000000u
#define KSEG2_BASE              0xC0000000u

#define DRAM_PHYS_BASE          0x40000000u
#define DRAM_PHYS_SIZE          0x08000000u

#define PHYS_TO_KSEG0(pa)       ((unsigned)(pa) + 0x40000000u)
#define KSEG0_TO_PHYS(va)       ((unsigned)(va) - 0x40000000u)
#define PHYS_TO_KSEG1(pa)       ((unsigned)(pa) + 0x60000000u)
#define KSEG1_TO_PHYS(va)       ((unsigned)(va) - 0x60000000u)

#define MACH_PHYS_TO_CACHED(pa)     PHYS_TO_KSEG0(pa)
#define MACH_CACHED_TO_PHYS(va)     KSEG0_TO_PHYS(va)
#define MACH_PHYS_TO_UNCACHED(pa)   PHYS_TO_KSEG1(pa)
#define MACH_UNCACHED_TO_PHYS(va)   KSEG1_TO_PHYS(va)
#define MACH_IS_CACHED(va)          (((unsigned)(va) & 0xF8000000u) == 0x80000000u)
#define MACH_VIRT_TO_PHYS(va)       KSEG0_TO_PHYS(va)

/*
 * KSEG1 SoC Peripheral Windows (SPEC-002)
 */
#define PANO_SYS_BASE           0xB0000000u
#define PANO_SYS_ID             (*(volatile unsigned *)(PANO_SYS_BASE + 0x00u))
#define PANO_SYS_STATUS         (*(volatile unsigned *)(PANO_SYS_BASE + 0x04u))
#define PANO_CACHE_CTRL         (*(volatile unsigned *)(PANO_SYS_BASE + 0x08u))
#define PANO_SOFT_RESET         (*(volatile unsigned *)(PANO_SYS_BASE + 0x0Cu))
#define PANO_TIME_US_LO         (*(volatile unsigned *)(PANO_SYS_BASE + 0x10u))
#define PANO_TIME_US_HI         (*(volatile unsigned *)(PANO_SYS_BASE + 0x14u))
#define PANO_MTIMECMP_LO        (*(volatile unsigned *)(PANO_SYS_BASE + 0x18u))
#define PANO_MTIMECMP_HI        (*(volatile unsigned *)(PANO_SYS_BASE + 0x1Cu))
#define PANO_IRQ_PENDING        (*(volatile unsigned *)(PANO_SYS_BASE + 0x20u))
#define PANO_IRQ_ENABLE         (*(volatile unsigned *)(PANO_SYS_BASE + 0x24u))

#define PANO_GPIO_BASE          0xB0001000u
#define PANO_GPIO_OUT           (*(volatile unsigned *)(PANO_GPIO_BASE + 0x00u))
#define PANO_GPIO_IN            (*(volatile unsigned *)(PANO_GPIO_BASE + 0x04u))
#define PANO_UART_DATA          (*(volatile unsigned *)(PANO_GPIO_BASE + 0x10u))
#define PANO_UART_STATUS        (*(volatile unsigned *)(PANO_GPIO_BASE + 0x14u))
#define PANO_UART_BAUD          (*(volatile unsigned *)(PANO_GPIO_BASE + 0x18u))

#define PANO_UART_TX_FULL       (1u << 0)
#define PANO_UART_TX_EMPTY      (1u << 1)
#define PANO_UART_RX_EMPTY      (1u << 2)
#define PANO_UART_RX_FULL       (1u << 3)

#define PANO_SPI_BASE           0xB0002000u
#define PANO_ETH_BASE           0xB0005000u
#define PANO_VID_BASE           0xB0006000u
#define PANO_ULPI_BASE          0xB2000000u

#define PANO_IRQ_GPIO_BTN       (1u << 0)
#define PANO_IRQ_VGA            (1u << 2)
#define PANO_IRQ_USB            (1u << 3)
#define PANO_IRQ_ETH            (1u << 4)
#define PANO_IRQ_UART_RX        (1u << 5)

#define PANO_CACHE_FLUSH_I      (1u << 0)
#define PANO_CACHE_FLUSH_D      (1u << 1)
#define PANO_SOFT_RESET_MAGIC   0x52535401u

/*
 * Hazard3 Custom M-Mode TLB CSRs (SPEC-001)
 */
#define CSR_MTLB_INDEX          0x7C0
#define CSR_MTLB_RANDOM         0x7C1
#define CSR_MTLB_WIRED          0x7C2
#define CSR_MTLB_ENTRYHI        0x7C3
#define CSR_MTLB_ENTRYLO        0x7C4
#define CSR_MTLB_CMD            0x7C5
#define CSR_MTLB_CTRL           0x7C6
#define CSR_MTLB_STATUS         0x7C7

#define MTLB_CMD_TLBR           0
#define MTLB_CMD_TLBWI          1
#define MTLB_CMD_TLBWR          2
#define MTLB_CMD_TLBP           3
#define MTLB_CMD_FLUSH_ALL      4
#define MTLB_CMD_FLUSH_ASID     5
#define MTLB_CMD_FLUSH_NONGB    6

#define MTLB_REASON_NONE        0
#define MTLB_REASON_MISS        1
#define MTLB_REASON_INVALID     2
#define MTLB_REASON_MOD         3
#define MTLB_REASON_PERM        4
#define MTLB_REASON_SEG         5

#define MTLB_WIRED_COUNT        2
#define MTLB_ENTRIES            32

/*
 * Standard RISC-V M-mode CSR bits
 */
#define MSTATUS_MIE             (1u << 3)
#define MSTATUS_MPIE            (1u << 7)
#define MSTATUS_MPP_MASK        (3u << 11)
#define MSTATUS_MPP_U           (0u << 11)
#define MSTATUS_MPP_M           (3u << 11)
#define MSTATUS_MPRV            (1u << 17)

#define MIE_MTIE                (1u << 7)
#define MIE_MEIE                (1u << 11)

#define MCAUSE_INT_BIT          0x80000000u
#define MCAUSE_IRQ_TIMER        0x80000007u
#define MCAUSE_IRQ_EXT          0x8000000Bu
#define MCAUSE_ILLEGAL_INSN     2u
#define MCAUSE_BREAKPOINT       3u
#define MCAUSE_LOAD_MISALIGN    4u
#define MCAUSE_STORE_MISALIGN   6u
#define MCAUSE_ECALL_U          8u
#define MCAUSE_ECALL_M          11u
#define MCAUSE_INSTR_PAGE_FAULT 12u
#define MCAUSE_LOAD_PAGE_FAULT  13u
#define MCAUSE_STORE_PAGE_FAULT 15u

#ifndef LOCORE
static inline void
tlb_flush_icache(void)
{
    PANO_CACHE_CTRL = PANO_CACHE_FLUSH_I;
    __asm__ volatile ("fence iorw, iorw; fence.i" ::: "memory");
}
#endif

#endif /* _RISCV_MACHCONST_H_ */
