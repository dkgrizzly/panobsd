/*
 * Copyright (c) 2014 Serge Vakulenko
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

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/kernel.h>
#include <sys/conf.h>
#include <sys/file.h>
#include <sys/malloc.h>
#include <sys/mbuf.h>
#include <sys/msgbuf.h>
#include <sys/tty.h>
#include <sys/user.h>
#include <sys/proc.h>
#include <sys/sysctl.h>
#include <sys/mount.h>
#include <sys/dkstat.h>
#include <sys/dmap.h>
#include <sys/socket.h>
#include <sys/namei.h>
#include <sys/map.h>
#include <sys/protosw.h>
#include <vm/vm.h>
#include <machine/cpu.h>
#include <machine/pte.h>
#include <machine/bootinfo.h>

#include <net/if.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/in_systm.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <netinet/ip_var.h>
#include <netinet/ip_mroute.h>
#include <netinet/icmp_var.h>
#include <netinet/igmp_var.h>
#include <netinet/in_pcb.h>
#include <netinet/tcp.h>
#include <netinet/tcp_timer.h>
#include <netinet/tcp_var.h>
#include <netinet/udp.h>
#include <netinet/udp_var.h>

#include <nfs/rpcv2.h>
#include <nfs/nfsproto.h>
#include <nfs/nfs.h>
#include "pty.h"

extern dev_t cn_dev;
extern int uart_cnt;

/*
 * Names for intrcnt data (order must match struct intrcnt in cpu.h).
 */
static char intrnames[] =
    "clock\0"
    "softclock\0"
    "softnet\0"
    "uart\0"
    "audio\0"
    "ether\0";

/*
 * List of kernel symbols exported to libkvm via CPU_NLIST sysctl.
 */
static const struct {
    const char *name;
    const void *addr;
} ksym_nlist[] = {
    { "_allproc",       &allproc      },
    { "_avail_end",     &avail_end    },
    { "_avail_start",   &avail_start  },
    { "_averunnable",   &averunnable  },
    { "_boottime",      &boottime     },
    { "_bucket",        &bucket       },
    { "_ccpu",          &ccpu         },
    { "_cnt",           &cnt          },
    { "_cp_time",       &cp_time      },
    { "_dk_busy",       &dk_busy      },
    { "_dk_ndrive",     &dk_ndrive    },
    { "_dk_seek",       &dk_seek      },
    { "_dk_time",       &dk_time      },
    { "_dk_wds",        &dk_wds       },
    { "_dk_wpms",       &dk_wpms      },
    { "_dk_xfer",       &dk_xfer      },
    { "_dmmax",         &dmmax        },
    { "_eintrcnt",      (const char *)&intrcnt + sizeof(intrcnt) },
    { "_eintrnames",    intrnames + sizeof(intrnames)            },
    { "_filehead",      &filehead     },
    { "_fscale",        &fscale       },
    { "_hz",            &hz           },
    { "_icmpstat",      &icmpstat     },
    { "_ifnet",         &ifnet        },
    { "_igmpstat",      &igmpstat     },
    { "_intrcnt",       &intrcnt      },
    { "_intrnames",     intrnames     },
    { "_ip_mrtproto",   &ip_mrtproto  },
    { "_ipstat",        &ipstat       },
    { "_kmemstats",     &kmemstats    },
    { "_maxfiles",      &maxfiles     },
    { "_mbstat",        &mbstat       },
    { "_mountlist",     &mountlist    },
    { "_mrtstat",       &mrtstat      },
    { "_mrttable",      &mrttable     },
    { "_msgbufp",       &msgbufp      },
    { "_nchstats",      &nchstats     },
    { "_nfiles",        &nfiles       },
    { "_nfsstats",      &nfsstats     },
    { "_nprocs",        &nprocs       },
#if NPTY > 0
    { "_npty",          &npty         },
#endif
    { "_nswap",         &nswap        },
    { "_nswapmap",      &nswapmap     },
    { "_nswdev",        &nswdev       },
    { "_numvnodes",     &numvnodes    },
    { "_profhz",        &profhz       },
#if NPTY > 0
    { "_pt_tty",        &pt_tty       },
#endif
    { "_rtstat",        &rtstat       },
    { "_rt_tables",     &rt_tables    },
    { "_stathz",        &stathz       },
    { "_swapmap",       &swapmap      },
    { "_swdevt",        &swdevt       },
    { "Sysmap",         &Sysmap       },
    { "Sysmapsize",     &Sysmapsize   },
    { "_tcb",           &tcb          },
    { "_tcpstat",       &tcpstat      },
    { "_tk_nin",        &tk_nin       },
    { "_tk_nout",       &tk_nout      },
    { "_total",         &total        },
    { "_uart_cnt",      &uart_cnt     },
    { "_uart_tty",      &uart_tty     },
    { "_udb",           &udb          },
    { "_udpstat",       &udpstat      },
    { "_unixsw",        &unixsw       },
    { "_viftable",      &viftable     },
    { "_zombproc",      &zombproc     },
    { NULL,             NULL          },
};

int
cpu_sysctl(int *name, u_int namelen, void *oldp, size_t *oldlenp,
    void *newp, size_t newlen, struct proc *p)
{
    char buf[32];
    int i, error;

    if (namelen != 1)
        return ENOTDIR;

    switch (name[0]) {
    case CPU_CONSDEV:
        return sysctl_rdstruct(oldp, oldlenp, newp, &cn_dev, sizeof(cn_dev));
    case CPU_NLIST:
        if (newp == NULL || newlen == 0 || newlen > sizeof(buf))
            return EINVAL;
        error = copyinstr(newp, buf, sizeof(buf), NULL);
        if (error)
            return error;
        for (i = 0; ksym_nlist[i].name != NULL; i++) {
            if (strcmp(buf, ksym_nlist[i].name) == 0) {
                u_long addr = (u_long)ksym_nlist[i].addr;
                if (!oldp)
                    return 0;
                if (*oldlenp < sizeof(addr))
                    return ENOMEM;
                *oldlenp = sizeof(addr);
                return copyout(&addr, oldp, sizeof(addr));
            }
        }
        return EOPNOTSUPP;
    case CPU_BOOTARGS:
        return sysctl_rdstring(oldp, oldlenp, newp,
            bootinfo_valid ? bootinfo.bootargs : "");
    default:
        break;
    }
    return EOPNOTSUPP;
}
