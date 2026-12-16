/*
 * Copyright (c) 1991, 1993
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

#include "SYS.h"

/*
 * setjmp / longjmp backed by struct sigcontext (35 ints inside jmp_buf[36])
 */
ENTRY(setjmp)
	addi	sp, sp, -32
	sw	ra, 28(sp)
	sw	a0, 24(sp)

	li	a0, 0
	call	sigblock
	lw	t1, 24(sp)
	sw	a0, 4(t1)		/* sc_mask */

	li	a0, 0
	mv	a1, sp			/* struct sigaltstack (12 bytes at 0..8(sp)) */
	call	sigaltstack
	lw	t1, 24(sp)
	lw	t2, 8(sp)		/* ss_flags */
	andi	t2, t2, 1
	sw	t2, 0(t1)		/* sc_onstack */

	lw	ra, 28(sp)
	addi	sp, sp, 32
	mv	a0, t1

	sw	ra, 8(a0)		/* sc_pc */
	li	t0, 0xACEDBADE
	sw	t0, 12(a0)		/* sc_regs[0] magic */
	sw	ra, ((1 + 3) * 4)(a0)
	sw	sp, ((2 + 3) * 4)(a0)
	sw	gp, ((3 + 3) * 4)(a0)
	sw	tp, ((4 + 3) * 4)(a0)
	sw	s0, ((8 + 3) * 4)(a0)
	sw	s1, ((9 + 3) * 4)(a0)
	sw	s2, ((18 + 3) * 4)(a0)
	sw	s3, ((19 + 3) * 4)(a0)
	sw	s4, ((20 + 3) * 4)(a0)
	sw	s5, ((21 + 3) * 4)(a0)
	sw	s6, ((22 + 3) * 4)(a0)
	sw	s7, ((23 + 3) * 4)(a0)
	sw	s8, ((24 + 3) * 4)(a0)
	sw	s9, ((25 + 3) * 4)(a0)
	sw	s10, ((26 + 3) * 4)(a0)
	sw	s11, ((27 + 3) * 4)(a0)
	li	a0, 0
	ret

ENTRY(longjmp)
	lw	t0, 12(a0)
	li	t1, 0xACEDBADE
	bne	t0, t1, 2f
	bnez	a1, 1f
	li	a1, 1
1:
	sw	a1, ((10 + 3) * 4)(a0)	/* sc_regs[a0] = val */
	li	a7, SYS_sigreturn
	ecall
2:
	call	longjmperror
	call	abort
	ebreak
