# PanoBSD PANOG2B Kernel Build Rules (GNU Make)

TOPDIR   ?= $(CURDIR)
KBUILD   ?= $(TOPDIR)/build/kernel
RVPREFIX ?= riscv64-unknown-elf-
CC       := $(RVPREFIX)gcc
AS       := $(RVPREFIX)gcc
LD       := $(RVPREFIX)ld
OBJCOPY  := $(RVPREFIX)objcopy
SIZE     := $(RVPREFIX)size

RVFLAGS  := -march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32
KDEFS    := -DKERNEL -D_KERNEL -DPANOG2B -DDIAGNOSTIC -DINET -DNFS \
            -DSWAPPAGER -DVNODEPAGER -DDEVPAGER -DFIFO -DFFS \
            -DNKMEMCLUSTERS=1024 -DNMBCLUSTERS=512 -DNBUF=256 -DBUFPAGES=512 \
            -DHZ=100 -DTIMEZONE=0 -DDST=0 -DMAXUSERS=16 -DCONS_MAJOR=17 -DCONS_MINOR=0
KINC     := -I$(KBUILD) -I$(TOPDIR)/sys/riscv/conf -I$(TOPDIR)/sys
KCFLAGS  := $(RVFLAGS) -Os -ffreestanding -nostdinc -fno-builtin -fno-pic \
            -fcommon -std=gnu89 -Wall -Wno-implicit-int -Wno-implicit-function-declaration \
            -Wno-return-type -Wno-pointer-sign -Wno-format $(KDEFS) $(KINC)

LDSCRIPT := $(TOPDIR)/sys/riscv/conf/vmunix.ld

MI_SRCS := \
	sys/kern/init_main.c \
	sys/kern/init_sysent.c \
	sys/kern/kern_acct.c \
	sys/kern/kern_clock.c \
	sys/kern/kern_descrip.c \
	sys/kern/kern_exec.c \
	sys/kern/kern_exit.c \
	sys/kern/kern_fork.c \
	sys/kern/kern_ktrace.c \
	sys/kern/kern_malloc.c \
	sys/kern/kern_physio.c \
	sys/kern/kern_proc.c \
	sys/kern/kern_prot.c \
	sys/kern/kern_resource.c \
	sys/kern/kern_sig.c \
	sys/kern/kern_subr.c \
	sys/kern/kern_synch.c \
	sys/kern/kern_sysctl.c \
	sys/kern/kern_time.c \
	sys/kern/kern_xxx.c \
	sys/kern/kern_lock.c \
	sys/kern/subr_log.c \
	sys/kern/subr_prf.c \
	sys/kern/subr_prof.c \
	sys/kern/subr_rmap.c \
	sys/kern/subr_xxx.c \
	sys/kern/sys_generic.c \
	sys/kern/sys_process.c \
	sys/kern/sys_socket.c \
	sys/kern/tty.c \
	sys/kern/tty_compat.c \
	sys/kern/tty_conf.c \
	sys/kern/tty_pty.c \
	sys/kern/tty_subr.c \
	sys/kern/tty_tty.c \
	sys/kern/uipc_domain.c \
	sys/kern/uipc_mbuf.c \
	sys/kern/uipc_proto.c \
	sys/kern/uipc_socket.c \
	sys/kern/uipc_socket2.c \
	sys/kern/uipc_syscalls.c \
	sys/kern/uipc_usrreq.c \
	sys/kern/vfs_bio.c \
	sys/kern/vfs_cache.c \
	sys/kern/vfs_cluster.c \
	sys/kern/vfs_conf.c \
	sys/kern/vfs_init.c \
	sys/kern/vfs_lookup.c \
	sys/kern/vfs_subr.c \
	sys/kern/vfs_syscalls.c \
	sys/kern/vfs_vnops.c \
	sys/miscfs/deadfs/dead_vnops.c \
	sys/miscfs/fifofs/fifo_vnops.c \
	sys/miscfs/specfs/spec_vnops.c \
	sys/net/if.c \
	sys/net/if_ethersubr.c \
	sys/net/if_loop.c \
	sys/net/radix.c \
	sys/net/raw_cb.c \
	sys/net/raw_usrreq.c \
	sys/net/route.c \
	sys/net/rtsock.c \
	sys/netinet/if_ether.c \
	sys/netinet/igmp.c \
	sys/netinet/in.c \
	sys/netinet/in_cksum.c \
	sys/netinet/in_pcb.c \
	sys/netinet/in_proto.c \
	sys/netinet/ip_icmp.c \
	sys/netinet/ip_input.c \
	sys/netinet/ip_output.c \
	sys/netinet/raw_ip.c \
	sys/netinet/tcp_input.c \
	sys/netinet/tcp_output.c \
	sys/netinet/tcp_subr.c \
	sys/netinet/tcp_timer.c \
	sys/netinet/tcp_usrreq.c \
	sys/netinet/udp_usrreq.c \
	sys/nfs/nfs_bio.c \
	sys/nfs/nfs_node.c \
	sys/nfs/nfs_nqlease.c \
	sys/nfs/nfs_serv.c \
	sys/nfs/nfs_socket.c \
	sys/nfs/nfs_srvcache.c \
	sys/nfs/nfs_subs.c \
	sys/nfs/nfs_syscalls.c \
	sys/nfs/nfs_vfsops.c \
	sys/nfs/nfs_vnops.c \
	sys/ufs/ffs/ffs_alloc.c \
	sys/ufs/ffs/ffs_balloc.c \
	sys/ufs/ffs/ffs_inode.c \
	sys/ufs/ffs/ffs_subr.c \
	sys/ufs/ffs/ffs_tables.c \
	sys/ufs/ffs/ffs_vfsops.c \
	sys/ufs/ffs/ffs_vnops.c \
	sys/ufs/ufs/ufs_bmap.c \
	sys/ufs/ufs/ufs_disksubr.c \
	sys/ufs/ufs/ufs_ihash.c \
	sys/ufs/ufs/ufs_inode.c \
	sys/ufs/ufs/ufs_lockf.c \
	sys/ufs/ufs/ufs_lookup.c \
	sys/ufs/ufs/ufs_quota.c \
	sys/ufs/ufs/ufs_vfsops.c \
	sys/ufs/ufs/ufs_vnops.c \
	sys/vm/device_pager.c \
	sys/vm/swap_pager.c \
	sys/vm/vm_fault.c \
	sys/vm/vm_glue.c \
	sys/vm/vm_init.c \
	sys/vm/vm_kern.c \
	sys/vm/vm_map.c \
	sys/vm/vm_meter.c \
	sys/vm/vm_mmap.c \
	sys/vm/vm_object.c \
	sys/vm/vm_page.c \
	sys/vm/vm_pageout.c \
	sys/vm/vm_pager.c \
	sys/vm/vm_swap.c \
	sys/vm/vm_unix.c \
	sys/vm/vm_user.c \
	sys/vm/vnode_pager.c \
	sys/conf/param.c

MD_SRCS := \
	sys/riscv/riscv/autoconf.c \
	sys/riscv/riscv/clock.c \
	sys/riscv/riscv/conf.c \
	sys/riscv/riscv/cons.c \
	sys/riscv/riscv/machdep.c \
	sys/riscv/riscv/mem.c \
	sys/riscv/riscv/nfs_boot_pano.c \
	sys/riscv/riscv/pmap.c \
	sys/riscv/riscv/sys_machdep.c \
	sys/riscv/riscv/sysctl.c \
	sys/riscv/riscv/trap.c \
	sys/riscv/riscv/vm_machdep.c \
	sys/riscv/dev/uart_pano.c \
	sys/riscv/dev/md_pano.c \
	sys/riscv/dev/fb_pano.c \
	sys/riscv/dev/audio_pano.c \
	sys/riscv/dev/crypto_pano.c \
	sys/riscv/dev/usb_ulpi_pano.c \
	sys/riscv/dev/sd_usb_pano.c \
	sys/riscv/dev/if_pano.c \
	sys/riscv/conf/ioconf.c \
	sys/riscv/conf/swapvmunix.c

LIBKERN_SRCS := $(filter-out $(TOPDIR)/sys/libkern/mcount.c,$(wildcard $(TOPDIR)/sys/libkern/*.c))
LIBKERN_OBJS := $(patsubst $(TOPDIR)/%.c,$(KBUILD)/obj/%.o,$(LIBKERN_SRCS))

KOBJS := $(KBUILD)/obj/locore.o \
         $(patsubst %.c,$(KBUILD)/obj/%.o,$(MI_SRCS) $(MD_SRCS)) \
         $(KBUILD)/obj/vnode_if.o

all: $(TOPDIR)/build/vmunix.elf

$(KBUILD)/machine:
	@mkdir -p $(KBUILD)
	@ln -sfn $(TOPDIR)/sys/riscv/include $@

$(KBUILD)/vnode_if.h: $(TOPDIR)/sys/kern/vnode_if.src $(TOPDIR)/sys/kern/vnode_if.sh
	@mkdir -p $(KBUILD)
	@cd $(KBUILD) && sh $(TOPDIR)/sys/kern/vnode_if.sh $(TOPDIR)/sys/kern/vnode_if.src

$(KBUILD)/vnode_if.c: $(KBUILD)/vnode_if.h
	@true

$(KBUILD)/obj/locore.o: $(TOPDIR)/sys/riscv/riscv/locore.S $(KBUILD)/machine
	@mkdir -p $(dir $@)
	$(CC) $(RVFLAGS) -DLOCORE -DKERNEL $(KINC) -c $< -o $@

$(KBUILD)/obj/vnode_if.o: $(KBUILD)/vnode_if.c $(KBUILD)/vnode_if.h $(KBUILD)/machine
	@mkdir -p $(dir $@)
	$(CC) $(KCFLAGS) -c $< -o $@

$(KBUILD)/obj/sys/libkern/%.o: $(TOPDIR)/sys/libkern/%.c $(KBUILD)/machine
	@mkdir -p $(dir $@)
	$(CC) $(KCFLAGS) -I$(TOPDIR)/sys/libkern -I$(TOPDIR)/include -c $< -o $@

$(KBUILD)/obj/%.o: $(TOPDIR)/%.c $(KBUILD)/vnode_if.h $(KBUILD)/machine
	@mkdir -p $(dir $@)
	$(CC) $(KCFLAGS) -c $< -o $@

$(KBUILD)/vers.o: $(KOBJS) $(LIBKERN_OBJS) $(LDSCRIPT)
	@cd $(KBUILD) && sh $(TOPDIR)/sys/conf/newvers.sh
	$(CC) $(KCFLAGS) -c $(KBUILD)/vers.c -o $@

$(TOPDIR)/build/vmunix.elf: $(KOBJS) $(LIBKERN_OBJS) $(KBUILD)/vers.o $(LDSCRIPT)
	$(CC) $(RVFLAGS) -nostdlib -static -T $(LDSCRIPT) -Wl,-Map,$(KBUILD)/vmunix.map \
		-o $@ $(KOBJS) $(KBUILD)/vers.o $(LIBKERN_OBJS) -lgcc
	$(SIZE) $@

clean-kernel:
	rm -rf $(KBUILD) $(TOPDIR)/build/vmunix.elf
