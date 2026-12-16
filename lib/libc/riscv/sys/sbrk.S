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

	.data
	.balign	4
	.globl	minbrk
minbrk:
	.word	end
	.globl	curbrk
curbrk:
	.word	end

ENTRY(sbrk)
	lw	t1, curbrk
	add	t2, t1, a0
	mv	a0, t2
	li	a7, SYS_break
	ecall
	bnez	t0, 1f
	sw	t2, curbrk, t3
	mv	a0, t1
	ret
1:
	j	_cerror
