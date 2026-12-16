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

	.comm	environ, 4
	.comm	errno, 4

	.data
	.balign	4
	.globl	__progname
__progname:
	.word	.Lempty_str
.Lempty_str:
	.word	0

	.text
	.globl	__start
	.globl	_start
	.type	__start, @function
	.balign	4
__start:
_start:
	.option	push
	.option	norelax
	la	gp, __global_pointer$
	.option	pop

	/* Zero BSS segment [__bss_start, _end) */
	la	t0, __bss_start
	la	t1, _end
	bgeu	t0, t1, 2f
1:
	sw	zero, 0(t0)
	addi	t0, t0, 4
	bltu	t0, t1, 1b
2:
	/* Extract argc, argv, envp from initial user stack */
	lw	s0, 0(sp)		/* argc */
	addi	s1, sp, 4		/* argv */
	slli	t0, s0, 2
	add	s2, s1, t0
	addi	s2, s2, 4		/* envp */
	sw	s2, environ, t0

	/* Enforce 16-byte stack alignment per RV32 ABI */
	andi	sp, sp, -16

	/* Set __progname to basename(argv[0]) if argv[0] != NULL */
	lw	t1, 0(s1)
	beqz	t1, 4f
	mv	t2, t1
3:
	lbu	t3, 0(t2)
	beqz	t3, 5f
	li	t4, '/'
	bne	t3, t4, 6f
	addi	t1, t2, 1
6:
	addi	t2, t2, 1
	j	3b
5:
	sw	t1, __progname, t0
4:
	mv	a0, s0
	mv	a1, s1
	mv	a2, s2
	call	main
	call	exit
	ebreak

	.globl	moncontrol
	.type	moncontrol, @function
moncontrol:
	ret
