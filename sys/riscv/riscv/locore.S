/*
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

#ifndef LOCORE
#define LOCORE
#endif
#include <machine/param.h>
#include <machine/machConst.h>
#include <machine/pte.h>
#include <machine/reg.h>
#include <machine/assym.h>

	.section .text.boot, "ax", @progbits
	.globl	_start
	.type	_start, @function
	.balign	4
_start:
	/*
	 * Entered from panoboot in M-mode at PA 0x40000000 with MMU off.
	 * a0 = bootinfo_phys (0x46FF0000), a1 = magic (0x50425344).
	 */
	csrci	mstatus, MSTATUS_MIE
	csrw	mie, zero
	mv	s0, a0
	mv	s1, a1

	/* Clear TLB and set temporary identity map for 0x40000000 -> 0x40000000 */
	csrwi	CSR_MTLB_CMD, MTLB_CMD_FLUSH_ALL
	csrw	CSR_MTLB_WIRED, zero
	csrw	CSR_MTLB_INDEX, zero
	li	t0, 0x40000000
	csrw	CSR_MTLB_ENTRYHI, t0
	li	t0, (0x40000000 | PG_C | PG_X | PG_R | PG_V)
	csrw	CSR_MTLB_ENTRYLO, t0
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI

	la	t1, .Lkseg0_entry
	lui	t2, 0x40000
	add	t1, t1, t2
	csrwi	CSR_MTLB_CTRL, 1
	jr	t1

	.text
	.balign	4
.Lkseg0_entry:
	.option	push
	.option	norelax
	la	gp, __global_pointer$
	.option	pop
	/* Clear temporary identity entry and flush TLB */
	csrw	CSR_MTLB_INDEX, zero
	csrw	CSR_MTLB_ENTRYLO, zero
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI
	csrwi	CSR_MTLB_CMD, MTLB_CMD_FLUSH_ALL

	/* Establish temporary KSEG0 stack */
	la	sp, _boot_stack_top
	csrw	mscratch, zero

	/* Zero kernel .bss */
	la	t0, __bss_start
	la	t1, _end
	bgeu	t0, t1, .Lbss_done
.Lbss_loop:
	sw	zero, 0(t0)
	addi	t0, t0, 4
	bltu	t0, t1, .Lbss_loop
.Lbss_done:

	/* Set trap vector before C init */
	la	t0, riscv_trap_vector
	csrw	mtvec, t0

	/* mach_init(bootinfo_phys, magic) */
	mv	a0, s0
	mv	a1, s1
	call	mach_init

	/* Switch to wired proc0 KERNELSTACK and run MI main(0) */
	li	sp, KERNELSTACK
	mv	a0, zero
	call	main

	/*
	 * Forked child returning from main() -> start_init() arrives here
	 * to enter userland for the first time via trap_return_user.
	 */
	li	a0, (UADDR + U_PCB_REGS)
	j	trap_return_user

/*
 * Trap vector: dispatches U-mode and M-mode traps.
 * Fast-path TLB miss handler resolves valid USEG / KSEG2 PTEs without
 * building a full trapframe.
 */
	.globl	riscv_trap_vector
	.type	riscv_trap_vector, @function
	.balign	4
riscv_trap_vector:
	csrrw	sp, mscratch, sp
	bnez	sp, .Ltrap_from_u

	/* Trapped from M-mode: restore sp, mscratch stays 0 */
	csrrw	sp, mscratch, sp

	addi	sp, sp, -16
	sw	t0, 0(sp)
	sw	t1, 4(sp)
	sw	t2, 8(sp)
	sw	t3, 12(sp)

	csrr	t0, mcause
	li	t1, MCAUSE_INSTR_PAGE_FAULT
	bltu	t0, t1, .Lm_slow
	li	t1, MCAUSE_STORE_PAGE_FAULT
	bgtu	t0, t1, .Lm_slow
	li	t1, 14
	beq	t0, t1, .Lm_slow

	csrr	t0, CSR_MTLB_STATUS
	andi	t0, t0, 0x0F
	li	t1, MTLB_REASON_MISS
	bne	t0, t1, .Lm_slow

	csrr	t0, mtval
	li	t1, 0xC0000000
	bltu	t0, t1, .Lm_slow	/* Not KSEG2 */
	lw	t2, virtual_end
	bgeu	t0, t2, .Lm_slow
	sub	t0, t0, t1
	srli	t0, t0, PGSHIFT
	slli	t0, t0, 2
	lw	t1, Sysmap
	beqz	t1, .Lm_slow
	add	t1, t1, t0
	lw	t2, 0(t1)
	andi	t3, t2, PG_V
	beqz	t3, .Lm_slow
	csrw	CSR_MTLB_ENTRYLO, t2
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWR

	lw	t0, 0(sp)
	lw	t1, 4(sp)
	lw	t2, 8(sp)
	lw	t3, 12(sp)
	addi	sp, sp, 16
	mret

.Lm_slow:
	lw	t0, 0(sp)
	lw	t1, 4(sp)
	lw	t2, 8(sp)
	lw	t3, 12(sp)
	addi	sp, sp, 16

	addi	sp, sp, -TF_BYTES
	sw	ra, (TF_RA * 4)(sp)
	addi	ra, sp, TF_BYTES
	sw	ra, (TF_SP * 4)(sp)
	sw	gp, (TF_GP * 4)(sp)
	sw	tp, (TF_TP * 4)(sp)
	sw	t0, (TF_T0 * 4)(sp)
	sw	t1, (TF_T1 * 4)(sp)
	sw	t2, (TF_T2 * 4)(sp)
	sw	s0, (TF_S0 * 4)(sp)
	sw	s1, (TF_S1 * 4)(sp)
	sw	a0, (TF_A0 * 4)(sp)
	sw	a1, (TF_A1 * 4)(sp)
	sw	a2, (TF_A2 * 4)(sp)
	sw	a3, (TF_A3 * 4)(sp)
	sw	a4, (TF_A4 * 4)(sp)
	sw	a5, (TF_A5 * 4)(sp)
	sw	a6, (TF_A6 * 4)(sp)
	sw	a7, (TF_A7 * 4)(sp)
	sw	s2, (TF_S2 * 4)(sp)
	sw	s3, (TF_S3 * 4)(sp)
	sw	s4, (TF_S4 * 4)(sp)
	sw	s5, (TF_S5 * 4)(sp)
	sw	s6, (TF_S6 * 4)(sp)
	sw	s7, (TF_S7 * 4)(sp)
	sw	s8, (TF_S8 * 4)(sp)
	sw	s9, (TF_S9 * 4)(sp)
	sw	s10, (TF_S10 * 4)(sp)
	sw	s11, (TF_S11 * 4)(sp)
	sw	t3, (TF_T3 * 4)(sp)
	sw	t4, (TF_T4 * 4)(sp)
	sw	t5, (TF_T5 * 4)(sp)
	sw	t6, (TF_T6 * 4)(sp)
	csrr	t0, mepc
	sw	t0, (TF_PC * 4)(sp)
	csrr	t0, mstatus
	sw	t0, (TF_MSTATUS * 4)(sp)
	csrr	t0, mcause
	sw	t0, (TF_MCAUSE * 4)(sp)
	csrr	t0, mtval
	sw	t0, (TF_MTVAL * 4)(sp)
	sw	zero, (TF_ZERO * 4)(sp)

	.option	push
	.option	norelax
	la	gp, __global_pointer$
	.option	pop

	mv	s0, sp
	mv	a0, sp
	mv	a1, zero
	call	riscv_trap

	/* Restore M-mode context from s0 */
	csrci	mstatus, MSTATUS_MIE
	csrw	mscratch, zero
	lw	t0, (TF_PC * 4)(s0)
	csrw	mepc, t0
	lw	t0, (TF_MSTATUS * 4)(s0)
	csrw	mstatus, t0
	lw	ra, (TF_RA * 4)(s0)
	lw	gp, (TF_GP * 4)(s0)
	lw	tp, (TF_TP * 4)(s0)
	lw	t0, (TF_T0 * 4)(s0)
	lw	t1, (TF_T1 * 4)(s0)
	lw	t2, (TF_T2 * 4)(s0)
	lw	s1, (TF_S1 * 4)(s0)
	lw	a0, (TF_A0 * 4)(s0)
	lw	a1, (TF_A1 * 4)(s0)
	lw	a2, (TF_A2 * 4)(s0)
	lw	a3, (TF_A3 * 4)(s0)
	lw	a4, (TF_A4 * 4)(s0)
	lw	a5, (TF_A5 * 4)(s0)
	lw	a6, (TF_A6 * 4)(s0)
	lw	a7, (TF_A7 * 4)(s0)
	lw	s2, (TF_S2 * 4)(s0)
	lw	s3, (TF_S3 * 4)(s0)
	lw	s4, (TF_S4 * 4)(s0)
	lw	s5, (TF_S5 * 4)(s0)
	lw	s6, (TF_S6 * 4)(s0)
	lw	s7, (TF_S7 * 4)(s0)
	lw	s8, (TF_S8 * 4)(s0)
	lw	s9, (TF_S9 * 4)(s0)
	lw	s10, (TF_S10 * 4)(s0)
	lw	s11, (TF_S11 * 4)(s0)
	lw	t3, (TF_T3 * 4)(s0)
	lw	t4, (TF_T4 * 4)(s0)
	lw	t5, (TF_T5 * 4)(s0)
	lw	t6, (TF_T6 * 4)(s0)
	lw	sp, (TF_SP * 4)(s0)
	lw	s0, (TF_S0 * 4)(s0)
	mret

.Ltrap_from_u:
	/* sp = KERNELSTACK, mscratch = user sp */
	addi	sp, sp, -16
	sw	t0, 0(sp)
	sw	t1, 4(sp)
	sw	t2, 8(sp)
	sw	t3, 12(sp)

	csrr	t0, mcause
	li	t1, MCAUSE_INSTR_PAGE_FAULT
	bltu	t0, t1, .Lu_slow
	li	t1, MCAUSE_STORE_PAGE_FAULT
	bgtu	t0, t1, .Lu_slow
	li	t1, 14
	beq	t0, t1, .Lu_slow

	csrr	t0, CSR_MTLB_STATUS
	andi	t0, t0, 0x0F
	li	t1, MTLB_REASON_MISS
	bne	t0, t1, .Lu_slow

	csrr	t0, mtval
	bltz	t0, .Lu_slow		/* U-mode must be USEG */
	.option	push
	.option	norelax
	lw	t1, cur_segtab
	.option	pop
	beqz	t1, .Lu_slow
	srli	t2, t0, SEGSHIFT
	slli	t2, t2, 2
	add	t1, t1, t2
	lw	t1, 0(t1)
	beqz	t1, .Lu_slow
	srli	t2, t0, PGSHIFT
	andi	t2, t2, 0x3FF
	slli	t2, t2, 2
	add	t1, t1, t2
	lw	t2, 0(t1)
	andi	t3, t2, PG_V
	beqz	t3, .Lu_slow
	csrw	CSR_MTLB_ENTRYLO, t2
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWR

	lw	t0, 0(sp)
	lw	t1, 4(sp)
	lw	t2, 8(sp)
	lw	t3, 12(sp)
	addi	sp, sp, 16
	csrrw	sp, mscratch, sp
	mret

.Lu_slow:
	/* Preserve t0..t3 on sp[0..12], save remaining regs to UADDR+U_PCB_REGS */
	li	t0, (UADDR + U_PCB_REGS)
	sw	zero, (TF_ZERO * 4)(t0)
	sw	ra, (TF_RA * 4)(t0)
	sw	gp, (TF_GP * 4)(t0)
	sw	tp, (TF_TP * 4)(t0)
	sw	s0, (TF_S0 * 4)(t0)
	sw	s1, (TF_S1 * 4)(t0)
	sw	a0, (TF_A0 * 4)(t0)
	sw	a1, (TF_A1 * 4)(t0)
	sw	a2, (TF_A2 * 4)(t0)
	sw	a3, (TF_A3 * 4)(t0)
	sw	a4, (TF_A4 * 4)(t0)
	sw	a5, (TF_A5 * 4)(t0)
	sw	a6, (TF_A6 * 4)(t0)
	sw	a7, (TF_A7 * 4)(t0)
	sw	s2, (TF_S2 * 4)(t0)
	sw	s3, (TF_S3 * 4)(t0)
	sw	s4, (TF_S4 * 4)(t0)
	sw	s5, (TF_S5 * 4)(t0)
	sw	s6, (TF_S6 * 4)(t0)
	sw	s7, (TF_S7 * 4)(t0)
	sw	s8, (TF_S8 * 4)(t0)
	sw	s9, (TF_S9 * 4)(t0)
	sw	s10, (TF_S10 * 4)(t0)
	sw	s11, (TF_S11 * 4)(t0)
	sw	t4, (TF_T4 * 4)(t0)
	sw	t5, (TF_T5 * 4)(t0)
	sw	t6, (TF_T6 * 4)(t0)

	/* Save original t0..t3 from temporary frame */
	lw	t1, 0(sp)
	sw	t1, (TF_T0 * 4)(t0)
	lw	t1, 4(sp)
	sw	t1, (TF_T1 * 4)(t0)
	lw	t1, 8(sp)
	sw	t1, (TF_T2 * 4)(t0)
	lw	t1, 12(sp)
	sw	t1, (TF_T3 * 4)(t0)
	addi	sp, sp, 16		/* sp == KERNELSTACK */

	/* Save user sp from mscratch and clear mscratch = 0 */
	csrrw	t1, mscratch, zero
	sw	t1, (TF_SP * 4)(t0)

	csrr	t1, mepc
	sw	t1, (TF_PC * 4)(t0)
	csrr	t1, mstatus
	sw	t1, (TF_MSTATUS * 4)(t0)
	csrr	t1, mcause
	sw	t1, (TF_MCAUSE * 4)(t0)
	csrr	t1, mtval
	sw	t1, (TF_MTVAL * 4)(t0)

	.option	push
	.option	norelax
	la	gp, __global_pointer$
	.option	pop

	mv	a0, t0
	li	a1, 1
	call	riscv_trap

	li	a0, (UADDR + U_PCB_REGS)
	/* fallthrough to trap_return_user */

	.globl	trap_return_user
	.type	trap_return_user, @function
trap_return_user:
	csrci	mstatus, MSTATUS_MIE
	li	t0, KERNELSTACK
	csrw	mscratch, t0

	lw	t0, (TF_PC * 4)(a0)
	csrw	mepc, t0
	lw	t0, (TF_MSTATUS * 4)(a0)
	li	t1, ~MSTATUS_MPP_MASK
	and	t0, t0, t1
	ori	t0, t0, MSTATUS_MPIE	/* MPP=U (0), MPIE=1 */
	csrw	mstatus, t0

	mv	t6, a0
	lw	ra, (TF_RA * 4)(t6)
	lw	sp, (TF_SP * 4)(t6)
	lw	gp, (TF_GP * 4)(t6)
	lw	tp, (TF_TP * 4)(t6)
	lw	t0, (TF_T0 * 4)(t6)
	lw	t1, (TF_T1 * 4)(t6)
	lw	t2, (TF_T2 * 4)(t6)
	lw	s0, (TF_S0 * 4)(t6)
	lw	s1, (TF_S1 * 4)(t6)
	lw	a0, (TF_A0 * 4)(t6)
	lw	a1, (TF_A1 * 4)(t6)
	lw	a2, (TF_A2 * 4)(t6)
	lw	a3, (TF_A3 * 4)(t6)
	lw	a4, (TF_A4 * 4)(t6)
	lw	a5, (TF_A5 * 4)(t6)
	lw	a6, (TF_A6 * 4)(t6)
	lw	a7, (TF_A7 * 4)(t6)
	lw	s2, (TF_S2 * 4)(t6)
	lw	s3, (TF_S3 * 4)(t6)
	lw	s4, (TF_S4 * 4)(t6)
	lw	s5, (TF_S5 * 4)(t6)
	lw	s6, (TF_S6 * 4)(t6)
	lw	s7, (TF_S7 * 4)(t6)
	lw	s8, (TF_S8 * 4)(t6)
	lw	s9, (TF_S9 * 4)(t6)
	lw	s10, (TF_S10 * 4)(t6)
	lw	s11, (TF_S11 * 4)(t6)
	lw	t3, (TF_T3 * 4)(t6)
	lw	t4, (TF_T4 * 4)(t6)
	lw	t5, (TF_T5 * 4)(t6)
	lw	t6, (TF_T6 * 4)(t6)
	mret

/*
 * int savectx(struct pcb *pcb)
 * Saves callee-saved registers s0..s11, ra, sp, cur_cpl; returns 0.
 */
	.globl	savectx
	.type	savectx, @function
savectx:
	addi	t0, a0, U_PCB_CONTEXT
	sw	s0, 0(t0)
	sw	s1, 4(t0)
	sw	s2, 8(t0)
	sw	s3, 12(t0)
	sw	s4, 16(t0)
	sw	s5, 20(t0)
	sw	s6, 24(t0)
	sw	s7, 28(t0)
	sw	s8, 32(t0)
	sw	s9, 36(t0)
	sw	s10, 40(t0)
	sw	s11, 44(t0)
	sw	ra, 48(t0)
	sw	sp, 52(t0)
	lw	t1, cur_cpl
	sw	t1, 56(t0)
	mv	a0, zero
	ret

/*
 * int copykstack(struct user *up)
 * Saves context into up->u_pcb.pcb_context and copies active kernel stack
 * from UADDR..KERNELSTACK. Parent returns 0; child returns 1 via cpu_switch_asm.
 */
	.globl	copykstack
	.type	copykstack, @function
copykstack:
	addi	t0, a0, U_PCB_CONTEXT
	sw	s0, 0(t0)
	sw	s1, 4(t0)
	sw	s2, 8(t0)
	sw	s3, 12(t0)
	sw	s4, 16(t0)
	sw	s5, 20(t0)
	sw	s6, 24(t0)
	sw	s7, 28(t0)
	sw	s8, 32(t0)
	sw	s9, 36(t0)
	sw	s10, 40(t0)
	sw	s11, 44(t0)
	sw	ra, 48(t0)
	sw	sp, 52(t0)
	lw	t1, cur_cpl
	sw	t1, 56(t0)

	/* Copy active stack [sp, KERNELSTACK) to (char *)a0 + (sp - UADDR) */
	li	t1, UADDR
	sub	t1, sp, t1		/* offset inside u-area */
	add	t2, a0, t1		/* dst */
	mv	t1, sp			/* src */
	li	t3, KERNELSTACK
	bgeu	t1, t3, 2f
1:
	lw	t4, 0(t1)
	sw	t4, 0(t2)
	addi	t1, t1, 4
	addi	t2, t2, 4
	bltu	t1, t3, 1b
2:
	mv	a0, zero
	ret

/*
 * int cpu_switch_resume(struct pcb *old_pcb, unsigned upte0, unsigned upte1,
 *                       void *segtab, unsigned asid)
 * Saves old_pcb->pcb_context (if non-null), wires new UADDR slots 0..1,
 * sets cur_segtab & ASID, restores new UADDR->u_pcb.pcb_context, returns 1.
 */
	.globl	cpu_switch_resume
	.type	cpu_switch_resume, @function
cpu_switch_resume:
	beqz	a0, 1f
	addi	t0, a0, U_PCB_CONTEXT
	sw	s0, 0(t0)
	sw	s1, 4(t0)
	sw	s2, 8(t0)
	sw	s3, 12(t0)
	sw	s4, 16(t0)
	sw	s5, 20(t0)
	sw	s6, 24(t0)
	sw	s7, 28(t0)
	sw	s8, 32(t0)
	sw	s9, 36(t0)
	sw	s10, 40(t0)
	sw	s11, 44(t0)
	sw	ra, 48(t0)
	sw	sp, 52(t0)
	lw	t1, cur_cpl
	sw	t1, 56(t0)
1:
	csrci	mstatus, MSTATUS_MIE

	/* Update cur_segtab and current ASID */
	sw	a3, cur_segtab, t0
	andi	t1, a4, 0xFF
	csrw	CSR_MTLB_ENTRYHI, t1

	/* Wire slot 0: UADDR */
	csrw	CSR_MTLB_INDEX, zero
	li	t0, UADDR
	or	t0, t0, t1
	csrw	CSR_MTLB_ENTRYHI, t0
	csrw	CSR_MTLB_ENTRYLO, a1
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI

	/* Wire slot 1: UADDR + NBPG */
	li	t0, 1
	csrw	CSR_MTLB_INDEX, t0
	li	t0, (UADDR + NBPG)
	or	t0, t0, t1
	csrw	CSR_MTLB_ENTRYHI, t0
	csrw	CSR_MTLB_ENTRYLO, a2
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI

	/* Leave ASID active in ENTRYHI */
	csrw	CSR_MTLB_ENTRYHI, t1

	/* Restore callee-saved context from new wired UADDR */
	li	t0, (UADDR + U_PCB_CONTEXT)
	lw	s0, 0(t0)
	lw	s1, 4(t0)
	lw	s2, 8(t0)
	lw	s3, 12(t0)
	lw	s4, 16(t0)
	lw	s5, 20(t0)
	lw	s6, 24(t0)
	lw	s7, 28(t0)
	lw	s8, 32(t0)
	lw	s9, 36(t0)
	lw	s10, 40(t0)
	lw	s11, 44(t0)
	lw	ra, 48(t0)
	lw	sp, 52(t0)
	lw	t1, 56(t0)
	sw	t1, cur_cpl, t2

	li	a0, 1
	ret

/*
 * void switch_exit(struct proc *p)
 * Moves onto static KSEG0 idle stack before freed u-area vanishes.
 */
	.globl	switch_exit
	.type	switch_exit, @function
switch_exit:
	csrci	mstatus, MSTATUS_MIE
	la	sp, _idle_stack_top
	tail	switch_exit_c

/*
 * TLB CSR primitives matching sys/riscv/include/pte.h
 */
	.globl	tlb_set_asid
	.type	tlb_set_asid, @function
tlb_set_asid:
	csrr	t0, CSR_MTLB_ENTRYHI
	li	t1, ~0xFF
	and	t0, t0, t1
	andi	a0, a0, 0xFF
	or	t0, t0, a0
	csrw	CSR_MTLB_ENTRYHI, t0
	ret

	.globl	tlb_write_wired
	.type	tlb_write_wired, @function
tlb_write_wired:
	csrrci	t0, mstatus, MSTATUS_MIE
	csrr	t1, CSR_MTLB_ENTRYHI
	csrw	CSR_MTLB_INDEX, a0
	csrw	CSR_MTLB_ENTRYHI, a1
	csrw	CSR_MTLB_ENTRYLO, a2
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI
	csrw	CSR_MTLB_ENTRYHI, t1
	csrw	mstatus, t0
	ret

	.globl	tlb_flush_all
	.type	tlb_flush_all, @function
tlb_flush_all:
	csrwi	CSR_MTLB_CMD, MTLB_CMD_FLUSH_NONGB
	ret

	.globl	tlb_flush_asid
	.type	tlb_flush_asid, @function
tlb_flush_asid:
	csrrci	t0, mstatus, MSTATUS_MIE
	csrr	t1, CSR_MTLB_ENTRYHI
	li	t2, ~0xFF
	and	t2, t1, t2
	andi	a0, a0, 0xFF
	or	t2, t2, a0
	csrw	CSR_MTLB_ENTRYHI, t2
	csrwi	CSR_MTLB_CMD, MTLB_CMD_FLUSH_ASID
	csrw	CSR_MTLB_ENTRYHI, t1
	csrw	mstatus, t0
	ret

	.globl	tlb_flush_addr
	.type	tlb_flush_addr, @function
tlb_flush_addr:
	csrrci	t0, mstatus, MSTATUS_MIE
	csrr	t1, CSR_MTLB_ENTRYHI
	csrw	CSR_MTLB_ENTRYHI, a0
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBP
	csrr	t2, CSR_MTLB_INDEX
	bltz	t2, 1f
	csrw	CSR_MTLB_ENTRYLO, zero
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI
1:
	csrw	CSR_MTLB_ENTRYHI, t1
	csrw	mstatus, t0
	ret

	.globl	tlb_update
	.type	tlb_update, @function
tlb_update:
	csrrci	t0, mstatus, MSTATUS_MIE
	csrr	t1, CSR_MTLB_ENTRYHI
	csrw	CSR_MTLB_ENTRYHI, a0
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBP
	csrr	t2, CSR_MTLB_INDEX
	csrw	CSR_MTLB_ENTRYLO, a1
	bltz	t2, 1f
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWI
	j	2f
1:
	csrwi	CSR_MTLB_CMD, MTLB_CMD_TLBWR
2:
	csrw	CSR_MTLB_ENTRYHI, t1
	csrw	mstatus, t0
	ret

/*
 * Fast memory helpers
 * bcopy(const void *src, void *dst, size_t len)
 * ovbcopy(const void *src, void *dst, size_t len)
 */
	.globl	bcopy
	.type	bcopy, @function
	.globl	ovbcopy
	.type	ovbcopy, @function
bcopy:
ovbcopy:
	beqz	a2, 3f
	beq	a0, a1, 3f
	bgtu	a0, a1, .Lbcopy_fwd
	add	t0, a0, a2
	bleu	t0, a1, .Lbcopy_fwd
	/* Backward copy for overlapping dst > src */
	add	t1, a1, a2
1:
	addi	t0, t0, -1
	addi	t1, t1, -1
	lbu	t2, 0(t0)
	sb	t2, 0(t1)
	bgtu	t0, a0, 1b
	ret
.Lbcopy_fwd:
	/* Word fast path when aligned & >= 4 bytes */
	or	t0, a0, a1
	andi	t0, t0, 3
	bnez	t0, 2f
	li	t0, 16
	bltu	a2, t0, 4f
5:
	lw	t1, 0(a0)
	lw	t2, 4(a0)
	lw	t3, 8(a0)
	lw	t4, 12(a0)
	sw	t1, 0(a1)
	sw	t2, 4(a1)
	sw	t3, 8(a1)
	sw	t4, 12(a1)
	addi	a0, a0, 16
	addi	a1, a1, 16
	addi	a2, a2, -16
	bgeu	a2, t0, 5b
4:
	li	t0, 4
	bltu	a2, t0, 2f
1:
	lw	t1, 0(a0)
	sw	t1, 0(a1)
	addi	a0, a0, 4
	addi	a1, a1, 4
	addi	a2, a2, -4
	bgeu	a2, t0, 1b
2:
	beqz	a2, 3f
	lbu	t1, 0(a0)
	sb	t1, 0(a1)
	addi	a0, a0, 1
	addi	a1, a1, 1
	addi	a2, a2, -1
	j	2b
3:
	ret

	.globl	memcpy
	.type	memcpy, @function
memcpy:
	/* memcpy(dst, src, len) -> swap a0/a1, preserve return dst */
	mv	t5, a0
	mv	t6, a1
	mv	a0, t6
	mv	a1, t5
	mv	t6, ra
	call	.Lbcopy_fwd
	mv	a0, t5
	mv	ra, t6
	ret

	.globl	bzero
	.type	bzero, @function
bzero:
	beqz	a1, 3f
	andi	t0, a0, 3
	bnez	t0, 2f
	li	t0, 16
	bltu	a1, t0, 4f
5:
	sw	zero, 0(a0)
	sw	zero, 4(a0)
	sw	zero, 8(a0)
	sw	zero, 12(a0)
	addi	a0, a0, 16
	addi	a1, a1, -16
	bgeu	a1, t0, 5b
4:
	li	t0, 4
	bltu	a1, t0, 2f
1:
	sw	zero, 0(a0)
	addi	a0, a0, 4
	addi	a1, a1, -4
	bgeu	a1, t0, 1b
2:
	beqz	a1, 3f
	sb	zero, 0(a0)
	addi	a0, a0, 1
	addi	a1, a1, -1
	j	2b
3:
	ret

	.globl	memset
	.type	memset, @function
memset:
	mv	t3, a0
	andi	a1, a1, 0xFF
	beqz	a2, 4f
	/* Word fill when aligned and >= 4 bytes */
	andi	t0, a0, 3
	bnez	t0, 3f
	li	t0, 4
	bltu	a2, t0, 3f
	slli	t1, a1, 8
	or	t1, t1, a1
	slli	t2, t1, 16
	or	t1, t1, t2
	li	t0, 16
	bltu	a2, t0, 2f
1:
	sw	t1, 0(a0)
	sw	t1, 4(a0)
	sw	t1, 8(a0)
	sw	t1, 12(a0)
	addi	a0, a0, 16
	addi	a2, a2, -16
	bgeu	a2, t0, 1b
2:
	li	t0, 4
	bltu	a2, t0, 3f
5:
	sw	t1, 0(a0)
	addi	a0, a0, 4
	addi	a2, a2, -4
	bgeu	a2, t0, 5b
3:
	beqz	a2, 4f
	sb	a1, 0(a0)
	addi	a0, a0, 1
	addi	a2, a2, -1
	j	3b
4:
	mv	a0, t3
	ret

/*
 * Signal trampoline copied to top of user stack.
 * sigframe puts sf_sc at sp + 16.
 */
	.globl	sigcode
	.globl	esigcode
	.balign	4
sigcode:
	addi	a0, sp, 16
	li	a7, 103			/* SYS_sigreturn */
	ecall
	li	a7, 1			/* SYS_exit */
	ecall
esigcode:

	.data
	.globl	cur_segtab
	.balign	4
cur_segtab:
	.word	0

	.bss
	.balign	16
_boot_stack:
	.space	4096
_boot_stack_top:
	.balign	16
_idle_stack:
	.space	4096
_idle_stack_top:
