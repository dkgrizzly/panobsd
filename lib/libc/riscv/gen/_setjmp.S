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

ENTRY(_setjmp)
	sw	ra, 8(a0)
	li	t0, 0xACEDBADE
	sw	t0, 12(a0)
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

ENTRY(_longjmp)
	lw	t0, 12(a0)
	li	t1, 0xACEDBADE
	bne	t0, t1, 2f
	lw	ra, 8(a0)
	lw	sp, ((2 + 3) * 4)(a0)
	lw	gp, ((3 + 3) * 4)(a0)
	lw	tp, ((4 + 3) * 4)(a0)
	lw	s0, ((8 + 3) * 4)(a0)
	lw	s1, ((9 + 3) * 4)(a0)
	lw	s2, ((18 + 3) * 4)(a0)
	lw	s3, ((19 + 3) * 4)(a0)
	lw	s4, ((20 + 3) * 4)(a0)
	lw	s5, ((21 + 3) * 4)(a0)
	lw	s6, ((22 + 3) * 4)(a0)
	lw	s7, ((23 + 3) * 4)(a0)
	lw	s8, ((24 + 3) * 4)(a0)
	lw	s9, ((25 + 3) * 4)(a0)
	lw	s10, ((26 + 3) * 4)(a0)
	lw	s11, ((27 + 3) * 4)(a0)
	bnez	a1, 1f
	li	a1, 1
1:
	mv	a0, a1
	ret
2:
	call	longjmperror
	call	abort
	ebreak
