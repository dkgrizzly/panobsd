# PanoBSD RV32 Userland Build Rules (GNU Make)

TOPDIR   ?= $(CURDIR)
UBUILD   ?= $(TOPDIR)/build/userland
SYSROOT  := $(TOPDIR)/build/sysroot
ROOTFS   := $(TOPDIR)/build/rootfs
RVPREFIX ?= riscv64-unknown-elf-
CC       := $(RVPREFIX)gcc
AR       := $(RVPREFIX)ar
RANLIB   := $(RVPREFIX)ranlib
STRIP    := $(RVPREFIX)strip

RVFLAGS  := -march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32
UCFLAGS  := $(RVFLAGS) -Os -fno-builtin -fno-pic -fno-stack-protector -fcommon -std=gnu89 \
            -nostdinc -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv \
            -D__DBINTERFACE_PRIVATE -DNLS=0 -DNO_YP -D__BSD_VISIBLE=1 \
            -Wall -Wno-implicit-int -Wno-implicit-function-declaration \
            -Wno-return-type -Wno-pointer-sign -Wno-format -Wno-unused \
            -Wno-char-subscripts -Wno-parentheses

.DEFAULT_GOAL := all

LDSCRIPT := $(TOPDIR)/lib/csu/riscv/elf32-riscv.ld
ULDFLAGS := $(RVFLAGS) -nostdlib -static -Wl,-z,max-page-size=4096,-z,common-page-size=4096 \
            -T $(LDSCRIPT)

LIBC_A    := $(SYSROOT)/usr/lib/libc.a
LIBUTIL_A := $(SYSROOT)/usr/lib/libutil.a
LIBRPC_A  := $(SYSROOT)/usr/lib/librpc.a
CRT0_O    := $(SYSROOT)/usr/lib/crt0.o

# ---------------------------------------------------------------------------
# Sysroot headers
# ---------------------------------------------------------------------------
$(SYSROOT)/.headers_stamp:
	@mkdir -p $(SYSROOT)/usr/include $(SYSROOT)/usr/include/rpc $(SYSROOT)/usr/lib $(UBUILD)/obj
	@ln -sfn $(TOPDIR)/sys/riscv/include $(SYSROOT)/usr/include/machine
	@ln -sfn $(TOPDIR)/sys/sys $(SYSROOT)/usr/include/sys
	@ln -sfn $(TOPDIR)/sys/vm $(SYSROOT)/usr/include/vm
	@ln -sfn $(TOPDIR)/sys/ufs $(SYSROOT)/usr/include/ufs
	@ln -sfn $(TOPDIR)/sys/net $(SYSROOT)/usr/include/net
	@ln -sfn $(TOPDIR)/sys/netinet $(SYSROOT)/usr/include/netinet
	@ln -sfn $(TOPDIR)/sys/nfs $(SYSROOT)/usr/include/nfs
	@ln -sfn $(TOPDIR)/sys/miscfs $(SYSROOT)/usr/include/miscfs
	@for f in $(TOPDIR)/lib/librpc/rpc/*.h; do \
		ln -sfn $$f $(SYSROOT)/usr/include/rpc/$$(basename $$f); \
	done
	@for f in $(TOPDIR)/include/*; do \
		b=$$(basename $$f); \
		if [ "$$b" != "Makefile" ]; then ln -sfn $$f $(SYSROOT)/usr/include/$$b; fi; \
	done
	@for f in errno.h fcntl.h syslog.h termios.h; do \
		ln -sfn sys/$$f $(SYSROOT)/usr/include/$$f; \
	done
	@for f in float.h stdarg.h soundcard.h cryptoio.h; do \
		ln -sfn machine/$$f $(SYSROOT)/usr/include/$$f; \
	done
	@touch $@

# ---------------------------------------------------------------------------
# crt0.o
# ---------------------------------------------------------------------------
$(CRT0_O): $(TOPDIR)/lib/csu/riscv/crt0.S $(SYSROOT)/.headers_stamp
	$(CC) $(RVFLAGS) -I$(SYSROOT)/usr/include -c $< -o $@

# ---------------------------------------------------------------------------
# libc.a
# ---------------------------------------------------------------------------
LIBC_SYSCALLS := \
	accept access acct adjtime bind chdir chflags chmod chown chroot \
	close connect dup dup2 execve fchdir fchflags fchmod fchown fcntl \
	flock fpathconf fstat fstatfs fsync getdirentries getdtablesize \
	getegid geteuid getfh getfsstat getgid getgroups getitimer \
	getpeername getpgrp getpid getppid getpriority getrlimit getrusage \
	getsockname getsockopt gettimeofday getuid ioctl kill ktrace \
	lfs_bmapv lfs_markv lfs_segclean lfs_segwait link listen lstat \
	madvise mincore mkdir mkfifo mknod mlock mount mprotect msync \
	munlock munmap nfssvc open pathconf poll profil quotactl read \
	readlink readv recvfrom recvmsg rename revoke rmdir select sendmsg \
	sendto setegid seteuid setgid setgroups setitimer setpgid \
	setpriority setrlimit setsid setsockopt settimeofday setuid shutdown \
	sigaction sigaltstack socket socketpair stat statfs swapon symlink \
	sync umask undelete unlink unmount utimes vadvise wait4 write writev \
	__sysctl

LIBC_PSEUDOS := _exit _getlogin

LIBC_STUB_OBJS := $(patsubst %,$(UBUILD)/obj/sysstub/%.o,$(LIBC_SYSCALLS) $(LIBC_PSEUDOS))

LIBC_MD_ASMS := \
	lib/libc/riscv/sys/brk.S \
	lib/libc/riscv/sys/cerror.S \
	lib/libc/riscv/sys/exect.S \
	lib/libc/riscv/sys/fork.S \
	lib/libc/riscv/sys/Ovfork.S \
	lib/libc/riscv/sys/pipe.S \
	lib/libc/riscv/sys/ptrace.S \
	lib/libc/riscv/sys/reboot.S \
	lib/libc/riscv/sys/sbrk.S \
	lib/libc/riscv/sys/setlogin.S \
	lib/libc/riscv/sys/sigpending.S \
	lib/libc/riscv/sys/sigprocmask.S \
	lib/libc/riscv/sys/sigreturn.S \
	lib/libc/riscv/sys/sigsuspend.S \
	lib/libc/riscv/sys/syscall.S \
	lib/libc/riscv/gen/setjmp.S \
	lib/libc/riscv/gen/_setjmp.S

# MI gen sources (exclude MI files overridden in riscv/gen/ or obsolete)
LIBC_GEN_SRCS := $(filter-out \
	%/disklabel.c %/frexp.c %/nlist.c %/getgrent.c %/getnetgrent.c %/getloadavg.c, \
	$(wildcard $(TOPDIR)/lib/libc/gen/*.c)) \
	$(TOPDIR)/lib/libc/gen/getgrent.c

LIBC_STDIO_SRCS  := $(wildcard $(TOPDIR)/lib/libc/stdio/*.c)
LIBC_STDLIB_SRCS := $(wildcard $(TOPDIR)/lib/libc/stdlib/*.c)
LIBC_STRING_SRCS := $(wildcard $(TOPDIR)/lib/libc/string/*.c)
LIBC_COMPAT_SRCS := $(wildcard $(TOPDIR)/lib/libc/compat-43/*.c)
LIBC_LOCALE_SRCS := $(wildcard $(TOPDIR)/lib/libc/locale/*.c)
LIBC_QUAD_SRCS   := $(wildcard $(TOPDIR)/lib/libc/quad/*.c)
LIBC_REGEX_SRCS  := $(addprefix $(TOPDIR)/lib/libc/regex/,regcomp.c regerror.c regexec.c regfree.c)
LIBC_SYS_CSRCS   := $(wildcard $(TOPDIR)/lib/libc/sys/*.c)
LIBC_DB_SRCS := \
	$(wildcard $(TOPDIR)/lib/libc/db/btree/*.c) \
	$(wildcard $(TOPDIR)/lib/libc/db/db/*.c) \
	$(wildcard $(TOPDIR)/lib/libc/db/hash/*.c) \
	$(wildcard $(TOPDIR)/lib/libc/db/mpool/*.c) \
	$(wildcard $(TOPDIR)/lib/libc/db/recno/*.c)
LIBC_NET_SRCS := \
	$(TOPDIR)/lib/libc/riscv/net/htonl.c \
	$(TOPDIR)/lib/libc/net/getaddrinfo.c \
	$(TOPDIR)/lib/libc/net/gethostnamadr.c \
	$(TOPDIR)/lib/libc/net/getnameinfo.c \
	$(TOPDIR)/lib/libc/net/getnetbyaddr.c \
	$(TOPDIR)/lib/libc/net/getnetbyname.c \
	$(TOPDIR)/lib/libc/net/getnetent.c \
	$(TOPDIR)/lib/libc/net/getproto.c \
	$(TOPDIR)/lib/libc/net/getprotoent.c \
	$(TOPDIR)/lib/libc/net/getprotoname.c \
	$(TOPDIR)/lib/libc/net/getservbyname.c \
	$(TOPDIR)/lib/libc/net/getservbyport.c \
	$(TOPDIR)/lib/libc/net/getservent.c \
	$(TOPDIR)/lib/libc/net/herror.c \
	$(TOPDIR)/lib/libc/net/inet_addr.c \
	$(TOPDIR)/lib/libc/net/inet_lnaof.c \
	$(TOPDIR)/lib/libc/net/inet_makeaddr.c \
	$(TOPDIR)/lib/libc/net/inet_netof.c \
	$(TOPDIR)/lib/libc/net/inet_network.c \
	$(TOPDIR)/lib/libc/net/inet_ntoa.c \
	$(TOPDIR)/lib/libc/net/inet_ntop.c \
	$(TOPDIR)/lib/libc/net/inet_pton.c \
	$(TOPDIR)/lib/libc/net/linkaddr.c \
	$(TOPDIR)/lib/libc/net/rcmd.c \
	$(TOPDIR)/lib/libc/net/recv.c \
	$(TOPDIR)/lib/libc/net/res_comp.c \
	$(TOPDIR)/lib/libc/net/res_init.c \
	$(TOPDIR)/lib/libc/net/res_mkquery.c \
	$(TOPDIR)/lib/libc/net/res_query.c \
	$(TOPDIR)/lib/libc/net/res_send.c \
	$(TOPDIR)/lib/libc/net/send.c \
	$(TOPDIR)/lib/libc/net/sethostent.c
LIBC_MD_CSRCS := $(wildcard $(TOPDIR)/lib/libc/riscv/gen/*.c)

LIBC_CSRCS := \
	$(LIBC_GEN_SRCS) $(LIBC_STDIO_SRCS) $(LIBC_STDLIB_SRCS) \
	$(LIBC_STRING_SRCS) $(LIBC_COMPAT_SRCS) $(LIBC_LOCALE_SRCS) \
	$(LIBC_QUAD_SRCS) $(LIBC_REGEX_SRCS) $(LIBC_SYS_CSRCS) \
	$(LIBC_DB_SRCS) $(LIBC_NET_SRCS) $(LIBC_MD_CSRCS)

LIBC_COBJS := $(patsubst $(TOPDIR)/%.c,$(UBUILD)/obj/%.o,$(LIBC_CSRCS))
LIBC_AOBJS := $(patsubst %.S,$(UBUILD)/obj/%.o,$(LIBC_MD_ASMS))
LIBC_STR_EXTRA := \
	$(UBUILD)/obj/str_extra/bzero.o \
	$(UBUILD)/obj/str_extra/memmove.o \
	$(UBUILD)/obj/str_extra/memcpy.o \
	$(UBUILD)/obj/str_extra/strchr.o \
	$(UBUILD)/obj/str_extra/strrchr.o

LIBC_OBJS := $(LIBC_COBJS) $(LIBC_AOBJS) $(LIBC_STUB_OBJS) $(LIBC_STR_EXTRA)

$(UBUILD)/obj/sysstub/_exit.o: $(SYSROOT)/.headers_stamp $(TOPDIR)/lib/libc/riscv/SYS.h
	@mkdir -p $(dir $@)
	printf '#include "SYS.h"\nPSEUDO(_exit, exit)\n' | \
		$(CC) $(RVFLAGS) -x assembler-with-cpp -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv -c - -o $@

$(UBUILD)/obj/sysstub/_getlogin.o: $(SYSROOT)/.headers_stamp $(TOPDIR)/lib/libc/riscv/SYS.h
	@mkdir -p $(dir $@)
	printf '#include "SYS.h"\nPSEUDO(_getlogin, getlogin)\n' | \
		$(CC) $(RVFLAGS) -x assembler-with-cpp -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv -c - -o $@

$(UBUILD)/obj/sysstub/%.o: $(SYSROOT)/.headers_stamp $(TOPDIR)/lib/libc/riscv/SYS.h
	@mkdir -p $(dir $@)
	printf '#include "SYS.h"\nRSYSCALL($*)\n' | \
		$(CC) $(RVFLAGS) -x assembler-with-cpp -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv -c - -o $@

$(UBUILD)/obj/%.o: $(TOPDIR)/%.S $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(RVFLAGS) -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv -c $< -o $@

$(UBUILD)/obj/str_extra/bzero.o: $(TOPDIR)/lib/libc/string/memset.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DBZERO -c $< -o $@

$(UBUILD)/obj/str_extra/memmove.o: $(TOPDIR)/lib/libc/string/bcopy.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DMEMMOVE -c $< -o $@

$(UBUILD)/obj/str_extra/memcpy.o: $(TOPDIR)/lib/libc/string/bcopy.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DMEMCOPY -c $< -o $@

$(UBUILD)/obj/str_extra/strchr.o: $(TOPDIR)/lib/libc/string/index.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DSTRCHR -c $< -o $@

$(UBUILD)/obj/str_extra/strrchr.o: $(TOPDIR)/lib/libc/string/rindex.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DSTRRCHR -c $< -o $@

$(UBUILD)/obj/%.o: $(TOPDIR)/%.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -c $< -o $@

$(LIBC_A): $(LIBC_OBJS)
	rm -f $@
	$(AR) rcs $@ $(LIBC_OBJS)
	$(RANLIB) $@

# ---------------------------------------------------------------------------
# libutil.a
# ---------------------------------------------------------------------------
LIBUTIL_SRCS := $(wildcard $(TOPDIR)/lib/libutil/*.c)
LIBUTIL_OBJS := $(patsubst $(TOPDIR)/%.c,$(UBUILD)/obj/%.o,$(LIBUTIL_SRCS))

$(LIBUTIL_A): $(LIBUTIL_OBJS)
	rm -f $@
	$(AR) rcs $@ $(LIBUTIL_OBJS)
	$(RANLIB) $@

# ---------------------------------------------------------------------------
# librpc.a
# ---------------------------------------------------------------------------
LIBRPC_SRCS := $(filter-out %/xdr_float.c,$(wildcard $(TOPDIR)/lib/librpc/rpc/*.c))
LIBRPC_OBJS := $(patsubst $(TOPDIR)/%.c,$(UBUILD)/obj/%.o,$(LIBRPC_SRCS))

$(UBUILD)/obj/lib/librpc/rpc/%.o: $(TOPDIR)/lib/librpc/rpc/%.c $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -I$(TOPDIR)/lib/librpc -c $< -o $@

$(LIBRPC_A): $(LIBRPC_OBJS)
	rm -f $@
	$(AR) rcs $@ $(LIBRPC_OBJS)
	$(RANLIB) $@

# ---------------------------------------------------------------------------
# /sbin/init
# ---------------------------------------------------------------------------
$(ROOTFS)/sbin/init: $(TOPDIR)/sbin/init/init.c $(CRT0_O) $(LIBC_A) $(LIBUTIL_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/sbin/init
	$(CC) $(UCFLAGS) -DDEBUGSHELL -c $(TOPDIR)/sbin/init/init.c -o $(UBUILD)/sbin/init/init.o
	$(CC) $(ULDFLAGS) -o $(UBUILD)/sbin/init/init.elf $(CRT0_O) $(UBUILD)/sbin/init/init.o $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/sbin/init/init.elf

# ---------------------------------------------------------------------------
# /bin/sh (bin/ash)
# ---------------------------------------------------------------------------
ASH_DIR   := $(TOPDIR)/bin/ash
ASH_BUILD := $(UBUILD)/ash
ASH_GEN_C := \
	$(ASH_BUILD)/init.c \
	$(ASH_BUILD)/nodes.c \
	$(ASH_BUILD)/syntax.c \
	$(ASH_BUILD)/builtins.c \
	$(ASH_BUILD)/arith.c \
	$(ASH_BUILD)/arith_lex.c
ASH_BASE_SRCS := \
	alias.c cd.c error.c eval.c exec.c expand.c \
	input.c jobs.c mail.c main.c memalloc.c miscbltin.c \
	mystring.c options.c parser.c redir.c show.c trap.c output.c var.c
ASH_OBJS := \
	$(patsubst %.c,$(ASH_BUILD)/obj/%.o,$(ASH_BASE_SRCS)) \
	$(ASH_BUILD)/obj/init.o \
	$(ASH_BUILD)/obj/nodes.o \
	$(ASH_BUILD)/obj/syntax.o \
	$(ASH_BUILD)/obj/builtins.o \
	$(ASH_BUILD)/obj/arith.o \
	$(ASH_BUILD)/obj/arith_lex.o \
	$(ASH_BUILD)/obj/bltin_echo.o \
	$(ASH_BUILD)/obj/printf.o

$(ASH_BUILD)/mkinit: $(ASH_DIR)/mkinit.c
	@mkdir -p $(ASH_BUILD)
	gcc -O2 -fcommon $< -o $@

$(ASH_BUILD)/mknodes: $(ASH_DIR)/mknodes.c
	@mkdir -p $(ASH_BUILD)
	gcc -O2 -fcommon $< -o $@

$(ASH_BUILD)/mksyntax: $(ASH_DIR)/mksyntax.c $(ASH_DIR)/parser.h
	@mkdir -p $(ASH_BUILD)
	gcc -O2 -fcommon -I$(ASH_DIR) $< -o $@

$(ASH_BUILD)/token.def: $(ASH_DIR)/mktokens
	@mkdir -p $(ASH_BUILD)
	@cd $(ASH_BUILD) && sh $(ASH_DIR)/mktokens

$(ASH_BUILD)/builtins.c: $(ASH_DIR)/mkbuiltins $(ASH_DIR)/builtins.def
	@mkdir -p $(ASH_BUILD)
	@cd $(ASH_DIR) && sh mkbuiltins $(ASH_BUILD)

$(ASH_BUILD)/builtins.h: $(ASH_BUILD)/builtins.c
	@true

$(ASH_BUILD)/nodes.c: $(ASH_BUILD)/mknodes $(ASH_DIR)/nodetypes $(ASH_DIR)/nodes.c.pat
	@cd $(ASH_BUILD) && $(ASH_BUILD)/mknodes $(ASH_DIR)/nodetypes $(ASH_DIR)/nodes.c.pat

$(ASH_BUILD)/nodes.h: $(ASH_BUILD)/nodes.c
	@true

$(ASH_BUILD)/syntax.c: $(ASH_BUILD)/mksyntax
	@cd $(ASH_BUILD) && $(ASH_BUILD)/mksyntax

$(ASH_BUILD)/syntax.h: $(ASH_BUILD)/syntax.c
	@true

$(ASH_BUILD)/arith.c: $(ASH_DIR)/arith.y
	@mkdir -p $(ASH_BUILD)
	sed -e 's/=[[:space:]]*{/{/g' -e 's/yyerrok;//g' -e 's/yyclearin;//g' $< > $(ASH_BUILD)/arith_clean.y
	bison -y -d -o $(ASH_BUILD)/arith.c $(ASH_BUILD)/arith_clean.y
	cp $(ASH_BUILD)/arith.h $(ASH_BUILD)/y.tab.h

$(ASH_BUILD)/arith.h $(ASH_BUILD)/y.tab.h: $(ASH_BUILD)/arith.c
	@true

$(ASH_BUILD)/arith_lex.c: $(ASH_DIR)/arith_lex.l $(ASH_BUILD)/arith.h
	@mkdir -p $(ASH_BUILD)
	flex -8 -o $@ $<

$(ASH_BUILD)/init.c: $(ASH_BUILD)/mkinit $(patsubst %.c,$(ASH_DIR)/%.c,$(ASH_BASE_SRCS)) $(ASH_BUILD)/nodes.h $(ASH_BUILD)/syntax.h $(ASH_BUILD)/builtins.h $(ASH_BUILD)/token.def
	@cd $(ASH_BUILD) && $(ASH_BUILD)/mkinit 'true' $(patsubst %.c,$(ASH_DIR)/%.c,$(ASH_BASE_SRCS))

$(ASH_BUILD)/obj/bltin_echo.o: $(ASH_DIR)/bltin/echo.c $(ASH_BUILD)/builtins.h $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DSHELL -DNO_HISTORY -I$(ASH_BUILD) -I$(ASH_DIR) -c $< -o $@

$(ASH_BUILD)/obj/printf.o: $(TOPDIR)/usr.bin/printf/printf.c $(ASH_BUILD)/builtins.h $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	sed 's|\.\./\.\./bin/sh/bltin/bltin\.h|bltin/bltin.h|' $< > $(ASH_BUILD)/printf_ash.c
	$(CC) $(UCFLAGS) -DSHELL -DNO_HISTORY -I$(ASH_BUILD) -I$(ASH_DIR) -c $(ASH_BUILD)/printf_ash.c -o $@

$(ASH_BUILD)/obj/%.o: $(ASH_BUILD)/%.c $(ASH_BUILD)/nodes.h $(ASH_BUILD)/syntax.h $(ASH_BUILD)/builtins.h $(ASH_BUILD)/token.def $(ASH_BUILD)/arith.h $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DSHELL -DNO_HISTORY -I$(ASH_BUILD) -I$(ASH_DIR) -c $< -o $@

$(ASH_BUILD)/obj/%.o: $(ASH_DIR)/%.c $(ASH_BUILD)/nodes.h $(ASH_BUILD)/syntax.h $(ASH_BUILD)/builtins.h $(ASH_BUILD)/token.def $(ASH_BUILD)/arith.h $(SYSROOT)/.headers_stamp
	@mkdir -p $(dir $@)
	$(CC) $(UCFLAGS) -DSHELL -DNO_HISTORY -I$(ASH_BUILD) -I$(ASH_DIR) -c $< -o $@

$(ROOTFS)/bin/sh: $(ASH_OBJS) $(CRT0_O) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(CC) $(ULDFLAGS) -o $(ASH_BUILD)/sh.elf $(CRT0_O) $(ASH_OBJS) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(ASH_BUILD)/sh.elf

# ---------------------------------------------------------------------------
# Core userland utilities
# ---------------------------------------------------------------------------
define PROG_RULE
$(ROOTFS)/$(1): $(addprefix $(TOPDIR)/,$(2)) $(CRT0_O) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $(ROOTFS)/$(1)) $(UBUILD)/progs/$(notdir $(1))
	$(CC) $(UCFLAGS) -I$(TOPDIR)/$(dir $(firstword $(2))) $(ULDFLAGS) \
		-o $(UBUILD)/progs/$(notdir $(1))/prog.elf \
		$(CRT0_O) $(addprefix $(TOPDIR)/,$(2)) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $$@ $(UBUILD)/progs/$(notdir $(1))/prog.elf
endef

$(eval $(call PROG_RULE,bin/ls,bin/ls/ls.c bin/ls/cmp.c bin/ls/print.c bin/ls/stat_flags.c bin/ls/util.c))
$(eval $(call PROG_RULE,bin/cat,bin/cat/cat.c))
$(eval $(call PROG_RULE,bin/dd,bin/dd/args.c bin/dd/conv.c bin/dd/conv_tab.c bin/dd/dd.c bin/dd/misc.c bin/dd/position.c))
$(eval $(call PROG_RULE,bin/echo,bin/echo/echo.c))
$(eval $(call PROG_RULE,bin/pwd,bin/pwd/pwd.c))
$(eval $(call PROG_RULE,bin/mkdir,bin/mkdir/mkdir.c))
$(eval $(call PROG_RULE,bin/rm,bin/rm/rm.c))
$(eval $(call PROG_RULE,bin/cp,bin/cp/cp.c bin/cp/utils.c))
$(eval $(call PROG_RULE,bin/mv,bin/mv/mv.c))
$(eval $(call PROG_RULE,bin/sync,bin/sync/sync.c))
$(eval $(call PROG_RULE,bin/sleep,bin/sleep/sleep.c))
$(eval $(call PROG_RULE,bin/kill,bin/kill/kill.c))
$(eval $(call PROG_RULE,bin/stty,bin/stty/stty.c bin/stty/cchar.c bin/stty/gfmt.c bin/stty/key.c bin/stty/modes.c bin/stty/print.c bin/stty/util.c))
$(eval $(call PROG_RULE,usr/bin/uname,usr.bin/uname/uname.c))
$(eval $(call PROG_RULE,usr/bin/fbtest,userland/fbtest.c))
$(eval $(call PROG_RULE,usr/bin/audtest,userland/audtest.c))
$(eval $(call PROG_RULE,usr/bin/cryptotest,userland/cryptotest.c))
$(eval $(call PROG_RULE,usr/bin/mixer,userland/mixer.c))
$(eval $(call PROG_RULE,usr/bin/fbhead,userland/fbhead.c))
$(eval $(call PROG_RULE,sbin/reboot,sbin/reboot/reboot.c))
$(eval $(call PROG_RULE,usr/libexec/getty,userland/getty_console.c))
$(eval $(call PROG_RULE,sbin/ifconfig,sbin/ifconfig/ifconfig.c))
$(eval $(call PROG_RULE,sbin/ping,sbin/ping/ping.c))
$(eval $(call PROG_RULE,sbin/mount,sbin/mount/mount.c sbin/mount/mount_ufs.c sbin/mount/getmntopts.c sbin/mount/vfslist.c))
$(eval $(call PROG_RULE,sbin/dhclient,userland/dhclient.c))
$(eval $(call PROG_RULE,usr/libexec/telnetd,userland/telnetd_min.c))
$(eval $(call PROG_RULE,usr/bin/nettest,userland/nettest.c))
$(eval $(call PROG_RULE,sbin/swapon,sbin/swapon/swapon.c))
$(eval $(call PROG_RULE,usr/bin/sdtest,userland/sdtest.c))
$(eval $(call PROG_RULE,usr/bin/bootargs,userland/bootargs.c))
$(eval $(call PROG_RULE,sbin/fdisk,userland/fdisk.c))
$(eval $(call PROG_RULE,sbin/rcorder,sbin/rcorder/rcorder.c))
$(eval $(call PROG_RULE,bin/test,bin/test/test.c bin/test/operators.c))

$(ROOTFS)/bin/[: $(ROOTFS)/bin/test
	@ln -f $< $@

$(ROOTFS)/sbin/halt: $(ROOTFS)/sbin/reboot
	@ln -f $< $@
$(eval $(call PROG_RULE,usr/sbin/dev_mkdb,usr.sbin/dev_mkdb/dev_mkdb.c))

$(ROOTFS)/sbin/fsck: $(TOPDIR)/userland/fsck.sh
	@mkdir -p $(dir $@)
	cp $< $@
	chmod 0755 $@

$(ROOTFS)/bin/df: $(TOPDIR)/bin/df/df.c $(TOPDIR)/sbin/mount/vfslist.c $(CRT0_O) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/df
	$(CC) $(UCFLAGS) -I$(TOPDIR)/bin/df -I$(TOPDIR)/sbin/mount $(ULDFLAGS) \
		-o $(UBUILD)/progs/df/prog.elf \
		$(CRT0_O) $(TOPDIR)/bin/df/df.c $(TOPDIR)/sbin/mount/vfslist.c $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/df/prog.elf

$(ROOTFS)/sbin/umount: $(TOPDIR)/sbin/umount/umount.c $(TOPDIR)/sbin/mount/vfslist.c $(CRT0_O) $(LIBRPC_A) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/umount
	$(CC) $(UCFLAGS) -I$(TOPDIR)/sbin/umount -I$(TOPDIR)/sbin/mount $(ULDFLAGS) \
		-o $(UBUILD)/progs/umount/prog.elf \
		$(CRT0_O) $(TOPDIR)/sbin/umount/umount.c $(TOPDIR)/sbin/mount/vfslist.c $(LIBRPC_A) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/umount/prog.elf

$(ROOTFS)/sbin/newfs: $(TOPDIR)/sbin/newfs/newfs.c $(TOPDIR)/sbin/newfs/mkfs.c $(TOPDIR)/sbin/mount/getmntopts.c $(TOPDIR)/sbin/newfs/scan_scaled.c $(CRT0_O) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/newfs
	$(CC) $(UCFLAGS) -I$(TOPDIR)/sbin/newfs -I$(TOPDIR)/sbin/mount $(ULDFLAGS) \
		-o $(UBUILD)/progs/newfs/prog.elf \
		$(CRT0_O) $(TOPDIR)/sbin/newfs/newfs.c $(TOPDIR)/sbin/newfs/mkfs.c $(TOPDIR)/sbin/mount/getmntopts.c $(TOPDIR)/sbin/newfs/scan_scaled.c $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/newfs/prog.elf

FSCK_FFS_SRCS := \
	$(TOPDIR)/sbin/fsck_ffs/dir.c \
	$(TOPDIR)/sbin/fsck_ffs/inode.c \
	$(TOPDIR)/sbin/fsck_ffs/main.c \
	$(TOPDIR)/sbin/fsck_ffs/pass1.c \
	$(TOPDIR)/sbin/fsck_ffs/pass1b.c \
	$(TOPDIR)/sbin/fsck_ffs/pass2.c \
	$(TOPDIR)/sbin/fsck_ffs/pass3.c \
	$(TOPDIR)/sbin/fsck_ffs/pass4.c \
	$(TOPDIR)/sbin/fsck_ffs/pass5.c \
	$(TOPDIR)/sbin/fsck_ffs/setup.c \
	$(TOPDIR)/sbin/fsck_ffs/utilities.c \
	$(TOPDIR)/sys/ufs/ffs/ffs_subr.c \
	$(TOPDIR)/sys/ufs/ffs/ffs_tables.c \
	$(TOPDIR)/sbin/fsck_ffs/fsutil.c

$(ROOTFS)/sbin/fsck_ffs: $(FSCK_FFS_SRCS) $(CRT0_O) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/fsck_ffs
	$(CC) $(UCFLAGS) -I$(TOPDIR)/sbin/fsck_ffs -I$(TOPDIR)/sys $(ULDFLAGS) \
		-o $(UBUILD)/progs/fsck_ffs/prog.elf \
		$(CRT0_O) $(FSCK_FFS_SRCS) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/fsck_ffs/prog.elf

$(ROOTFS)/sbin/mount_nfs: $(TOPDIR)/sbin/mount_nfs/mount_nfs.c $(TOPDIR)/sbin/mount/getmntopts.c $(CRT0_O) $(LIBRPC_A) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/mount_nfs
	$(CC) $(UCFLAGS) -DNFS -I$(TOPDIR)/sbin/mount -I$(TOPDIR)/sbin/mount_nfs $(ULDFLAGS) \
		-o $(UBUILD)/progs/mount_nfs/prog.elf \
		$(CRT0_O) $(TOPDIR)/sbin/mount_nfs/mount_nfs.c $(TOPDIR)/sbin/mount/getmntopts.c $(LIBRPC_A) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/mount_nfs/prog.elf

$(UBUILD)/progs/route/keywords.h: $(TOPDIR)/sbin/route/keywords
	@mkdir -p $(dir $@)
	sed -e '/^#/d' -e '/^$$/d' $< > $(UBUILD)/progs/route/_keywords.tmp
	tr a-z A-Z < $(UBUILD)/progs/route/_keywords.tmp | paste $(UBUILD)/progs/route/_keywords.tmp - | \
	    awk '{ if (NF > 1) printf "#define\tK_%s\t%d\n\t{\"%s\", K_%s},\n", $$2, NR, $$1, $$2 }' > $@
	rm -f $(UBUILD)/progs/route/_keywords.tmp

$(ROOTFS)/sbin/route: $(TOPDIR)/sbin/route/route.c $(TOPDIR)/sbin/route/ccitt_addr.c $(UBUILD)/progs/route/keywords.h $(CRT0_O) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@) $(UBUILD)/progs/route
	$(CC) $(UCFLAGS) -I$(UBUILD)/progs/route -I$(TOPDIR)/sbin/route $(ULDFLAGS) \
		-o $(UBUILD)/progs/route/prog.elf \
		$(CRT0_O) $(TOPDIR)/sbin/route/route.c $(TOPDIR)/sbin/route/ccitt_addr.c $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(STRIP) -s -o $@ $(UBUILD)/progs/route/prog.elf

USERLAND_BINS := \
	$(ROOTFS)/sbin/init \
	$(ROOTFS)/bin/sh \
	$(ROOTFS)/bin/ls \
	$(ROOTFS)/bin/cat \
	$(ROOTFS)/bin/dd \
	$(ROOTFS)/bin/echo \
	$(ROOTFS)/bin/pwd \
	$(ROOTFS)/bin/mkdir \
	$(ROOTFS)/bin/rm \
	$(ROOTFS)/bin/cp \
	$(ROOTFS)/bin/mv \
	$(ROOTFS)/bin/sync \
	$(ROOTFS)/bin/sleep \
	$(ROOTFS)/bin/kill \
	$(ROOTFS)/bin/stty \
	$(ROOTFS)/usr/bin/uname \
	$(ROOTFS)/usr/bin/fbtest \
	$(ROOTFS)/usr/bin/audtest \
	$(ROOTFS)/usr/bin/cryptotest \
	$(ROOTFS)/usr/bin/mixer \
	$(ROOTFS)/usr/bin/fbhead \
	$(ROOTFS)/sbin/reboot \
	$(ROOTFS)/usr/libexec/getty \
	$(ROOTFS)/sbin/ifconfig \
	$(ROOTFS)/sbin/ping \
	$(ROOTFS)/sbin/mount \
	$(ROOTFS)/sbin/mount_nfs \
	$(ROOTFS)/sbin/route \
	$(ROOTFS)/sbin/dhclient \
	$(ROOTFS)/usr/libexec/telnetd \
	$(ROOTFS)/usr/bin/nettest \
	$(ROOTFS)/bin/df \
	$(ROOTFS)/sbin/umount \
	$(ROOTFS)/sbin/newfs \
	$(ROOTFS)/sbin/fsck_ffs \
	$(ROOTFS)/sbin/fsck \
	$(ROOTFS)/sbin/fdisk \
	$(ROOTFS)/sbin/rcorder \
	$(ROOTFS)/sbin/halt \
	$(ROOTFS)/sbin/swapon \
	$(ROOTFS)/usr/bin/sdtest \
	$(ROOTFS)/usr/bin/bootargs \
	$(ROOTFS)/usr/sbin/dev_mkdb \
	$(ROOTFS)/bin/test \
	$(ROOTFS)/bin/[

.PHONY: all libc userland clean-userland
all: userland
libc: $(CRT0_O) $(LIBC_A) $(LIBUTIL_A) $(LIBRPC_A)
userland: libc $(USERLAND_BINS)

clean-userland:
	rm -rf $(UBUILD) $(SYSROOT) $(ROOTFS)
