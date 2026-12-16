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

ENTRY(sigprocmask)
	bnez	a1, 1f
	li	a0, 1			/* SIG_BLOCK */
	j	2f
1:
	lw	a1, 0(a1)
2:
	mv	t1, a2
	li	a7, SYS_sigprocmask
	ecall
	bnez	t0, 3f
	beqz	t1, 4f
	sw	a0, 0(t1)
4:
	li	a0, 0
	ret
3:
	j	_cerror
