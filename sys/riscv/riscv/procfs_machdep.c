/*
 * Copyright (c) 1994
 *      The Regents of the University of California.  All rights reserved.
 * Copyright (c) 1994 Jan-Simon Pendry
 * Copyright (c) 2026 PanoBSD Contributors. All rights reserved.
 *
 * This code is derived from software contributed to Berkeley by
 * Jan-Simon Pendry.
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
 *
 * THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/time.h>
#include <sys/kernel.h>
#include <sys/proc.h>
#include <sys/user.h>
#include <sys/vnode.h>
#include <machine/psl.h>
#include <machine/reg.h>
#include <machine/cpu.h>
#include <miscfs/procfs/procfs.h>

extern int cpu_singlestep(struct proc *p);

/*
 * Read the user-visible register set from p->p_addr->u_pcb.pcb_regs
 * (safe for any P_INMEM process; p_md.md_regs points at UADDR).
 */
int
procfs_read_regs(struct proc *p, struct reg *regs)
{
    if ((p->p_flag & P_INMEM) == 0)
        return (EIO);

    bcopy((void *)p->p_addr->u_pcb.pcb_regs, (void *)regs->r_regs,
        sizeof(regs->r_regs));

    return (0);
}

/*
 * Update the process's current register set while preserving mstatus and x0.
 */
int
procfs_write_regs(struct proc *p, struct reg *regs)
{
    int old_mstatus;

    if ((p->p_flag & P_INMEM) == 0)
        return (EIO);

    old_mstatus = p->p_addr->u_pcb.pcb_regs[TF_MSTATUS];
    bcopy((void *)regs->r_regs, (void *)p->p_addr->u_pcb.pcb_regs,
        sizeof(regs->r_regs));
    p->p_addr->u_pcb.pcb_regs[TF_MSTATUS] = old_mstatus;
    p->p_addr->u_pcb.pcb_regs[TF_ZERO] = 0;

    return (0);
}

int
procfs_read_fpregs(struct proc *p, struct fpreg *fpregs)
{
    return (EOPNOTSUPP);
}

int
procfs_write_fpregs(struct proc *p, struct fpreg *fpregs)
{
    return (EOPNOTSUPP);
}

int
procfs_sstep(struct proc *p, int sstep)
{
    if (sstep && cpu_singlestep(p))
        return (EIO);

    return (0);
}

void
procfs_fix_sstep(struct proc *p)
{
}
