# PanoBSD X11R6 + XRandR + XFS + Xauth + XDMCP Build Rules (GNU Make)

TOPDIR      ?= $(CURDIR)
XBUILD      ?= $(TOPDIR)/build/x11
XHBUILD     ?= $(TOPDIR)/build/x11_host
SYSROOT     := $(TOPDIR)/build/sysroot
ROOTFS_FULL ?= $(TOPDIR)/build/rootfs_full
RVPREFIX    ?= riscv64-unknown-elf-
PYTHON      ?= python3

RV_CC       := $(RVPREFIX)gcc
RV_AR       := $(RVPREFIX)ar
RV_RANLIB   := $(RVPREFIX)ranlib
RV_STRIP    := $(RVPREFIX)strip

HOST_CC     ?= gcc
HOST_AR     ?= ar
HOST_RANLIB ?= ranlib
HOST_SAN_FLAGS ?= -fsanitize=address,undefined -fno-omit-frame-pointer -g

RVFLAGS  := -march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32
LDSCRIPT := $(TOPDIR)/lib/csu/riscv/elf32-riscv.ld

UCFLAGS  := $(RVFLAGS) -Os -std=gnu99 -fno-builtin -fno-pic -fno-stack-protector -fcommon \
            -nostdinc -I$(SYSROOT)/usr/include -I$(TOPDIR)/lib/libc/riscv \
            -I$(TOPDIR)/x11/include -I$(TOPDIR)/x11/common \
            -D__DBINTERFACE_PRIVATE -DNLS=0 -DNO_YP -D__BSD_VISIBLE=1 \
            -Wall -Wno-pointer-sign -Wno-format -Wno-unused -Wno-char-subscripts -Wno-parentheses
ULDFLAGS := $(RVFLAGS) -nostdlib -static -Wl,-z,max-page-size=4096,-z,common-page-size=4096 -T $(LDSCRIPT)

HOST_CFLAGS := -std=gnu99 -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
               -I$(TOPDIR)/x11/include -I$(TOPDIR)/x11/common $(HOST_SAN_FLAGS)

LIBC_A      := $(SYSROOT)/usr/lib/libc.a
LIBUTIL_A   := $(SYSROOT)/usr/lib/libutil.a
LIBM_A      := $(SYSROOT)/usr/lib/libm.a
CRT0_O      := $(SYSROOT)/usr/lib/crt0.o

LIBXAU_RV      := $(SYSROOT)/usr/lib/libXau.a
LIBX11_RV      := $(SYSROOT)/usr/lib/libX11.a
LIBXRANDR_RV   := $(SYSROOT)/usr/lib/libXrandr.a

LIBXAU_HOST    := $(XHBUILD)/libXau.a
LIBX11_HOST    := $(XHBUILD)/libX11.a
LIBXRANDR_HOST := $(XHBUILD)/libXrandr.a

X11_BIN_DIR    := $(ROOTFS_FULL)/usr/X11R6/bin
X11_FONTS_MISC := $(ROOTFS_FULL)/usr/X11R6/lib/X11/fonts/misc
X11_ETC_DIR    := $(ROOTFS_FULL)/etc/X11

X11_HDRS := \
	$(TOPDIR)/x11/include/X11/X.h \
	$(TOPDIR)/x11/include/X11/Xatom.h \
	$(TOPDIR)/x11/include/X11/keysym.h \
	$(TOPDIR)/x11/include/X11/Xproto.h \
	$(TOPDIR)/x11/include/X11/Xlib.h \
	$(TOPDIR)/x11/include/X11/Xutil.h \
	$(TOPDIR)/x11/include/X11/Xauth.h \
	$(TOPDIR)/x11/include/X11/XdmWrap.h \
	$(TOPDIR)/x11/include/X11/extensions/randr.h \
	$(TOPDIR)/x11/include/X11/extensions/Xrandr.h

XFBDEV_SRCS := \
	$(TOPDIR)/x11/server/xfbdev.c \
	$(TOPDIR)/x11/server/xfbdev_auth.c \
	$(TOPDIR)/x11/server/xfbdev_render.c \
	$(TOPDIR)/x11/server/xfbdev_xkb.c \
	$(TOPDIR)/x11/server/xfbdev_fonts_colors.c \
	$(TOPDIR)/x11/server/xdmcp_client.c \
	$(TOPDIR)/x11/common/xdmcp_wire.c \
	$(TOPDIR)/x11/fonts/xfont_bdf_pcf.c \
	$(TOPDIR)/x11/fonts/xfs_client.c

XFS_SRCS := \
	$(TOPDIR)/x11/server/xfs.c \
	$(TOPDIR)/x11/fonts/xfont_bdf_pcf.c

XDM_SRCS := \
	$(TOPDIR)/x11/server/xdm.c \
	$(TOPDIR)/x11/common/xdmcp_wire.c

XFBDEV_RV_OBJS := $(patsubst $(TOPDIR)/x11/%.c,$(XBUILD)/obj/srv/%.o,$(XFBDEV_SRCS))
XFS_RV_OBJS    := $(patsubst $(TOPDIR)/x11/%.c,$(XBUILD)/obj/fs/%.o,$(XFS_SRCS))
XDM_RV_OBJS    := $(patsubst $(TOPDIR)/x11/%.c,$(XBUILD)/obj/dm/%.o,$(XDM_SRCS))

.PHONY: all x11-rv32 x11-host clean

all: x11-rv32

# ---------------------------------------------------------------------------
# RV32 sysroot headers + libraries + binaries + fonts + configs
# ---------------------------------------------------------------------------
$(SYSROOT)/.x11_headers_stamp: $(X11_HDRS)
	@mkdir -p $(SYSROOT)/usr/include/X11/extensions $(SYSROOT)/usr/lib
	@ln -sfn $(TOPDIR)/x11/include/X11/*.h $(SYSROOT)/usr/include/X11/
	@ln -sfn $(TOPDIR)/x11/include/X11/extensions/*.h $(SYSROOT)/usr/include/X11/extensions/
	@touch $@

$(XBUILD)/obj/xau.o: $(TOPDIR)/x11/libXau/xau.c $(SYSROOT)/.x11_headers_stamp
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(XBUILD)/obj/xdmauth.o: $(TOPDIR)/x11/libXau/xdmauth.c $(SYSROOT)/.x11_headers_stamp
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(LIBXAU_RV): $(XBUILD)/obj/xau.o $(XBUILD)/obj/xdmauth.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(RV_AR) rcs $@ $^
	$(RV_RANLIB) $@

$(XBUILD)/obj/xlib.o: $(TOPDIR)/x11/libX11/xlib.c $(SYSROOT)/.x11_headers_stamp $(TOPDIR)/x11/common/font8x16.h
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(XBUILD)/obj/xrandr.o: $(TOPDIR)/x11/libX11/xrandr.c $(SYSROOT)/.x11_headers_stamp
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(LIBX11_RV): $(XBUILD)/obj/xlib.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(RV_AR) rcs $@ $<
	$(RV_RANLIB) $@

$(LIBXRANDR_RV): $(XBUILD)/obj/xrandr.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(RV_AR) rcs $@ $<
	$(RV_RANLIB) $@

$(XBUILD)/obj/srv/%.o: $(TOPDIR)/x11/%.c $(SYSROOT)/.x11_headers_stamp $(TOPDIR)/x11/common/font8x16.h $(TOPDIR)/x11/common/xfont.h $(TOPDIR)/x11/common/xdmcp.h $(TOPDIR)/x11/server/xfbdev_internal.h
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(X11_BIN_DIR)/Xfbdev: $(XFBDEV_RV_OBJS) $(CRT0_O) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/Xfbdev.elf $(CRT0_O) $(XFBDEV_RV_OBJS) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/Xfbdev.elf

$(X11_BIN_DIR)/X: $(X11_BIN_DIR)/Xfbdev
	@mkdir -p $(dir $@)
	@ln -sfn Xfbdev $@

$(XBUILD)/obj/fs/%.o: $(TOPDIR)/x11/%.c $(SYSROOT)/.x11_headers_stamp $(TOPDIR)/x11/common/xfont.h $(TOPDIR)/x11/fonts/xfs_proto.h
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(X11_BIN_DIR)/xfs: $(XFS_RV_OBJS) $(CRT0_O) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xfs.elf $(CRT0_O) $(XFS_RV_OBJS) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xfs.elf

$(XBUILD)/obj/dm/%.o: $(TOPDIR)/x11/%.c $(SYSROOT)/.x11_headers_stamp $(TOPDIR)/x11/common/xdmcp.h
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(X11_BIN_DIR)/xdm: $(XDM_RV_OBJS) $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xdm.elf $(CRT0_O) $(XDM_RV_OBJS) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xdm.elf

$(XBUILD)/obj/cli/%.o: $(TOPDIR)/x11/clients/%.c $(SYSROOT)/.x11_headers_stamp $(TOPDIR)/x11/common/font8x16.h
	@mkdir -p $(dir $@)
	$(RV_CC) $(UCFLAGS) -c $< -o $@

$(X11_BIN_DIR)/twm: $(XBUILD)/obj/cli/twm.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/twm.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/twm.elf

$(X11_BIN_DIR)/xterm: $(XBUILD)/obj/cli/xterm.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBUTIL_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xterm.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBUTIL_A) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xterm.elf

$(X11_BIN_DIR)/xrandr: $(XBUILD)/obj/cli/xrandr.o $(CRT0_O) $(LIBXRANDR_RV) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xrandr.elf $(CRT0_O) $< $(LIBXRANDR_RV) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xrandr.elf

$(X11_BIN_DIR)/xsetroot: $(XBUILD)/obj/cli/xsetroot.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xsetroot.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xsetroot.elf

$(X11_BIN_DIR)/xclock: $(XBUILD)/obj/cli/xclock.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBM_A) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xclock.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBM_A) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xclock.elf

$(X11_BIN_DIR)/xinit: $(XBUILD)/obj/cli/xinit.o $(CRT0_O) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xinit.elf $(CRT0_O) $< $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xinit.elf

$(X11_BIN_DIR)/xauth: $(XBUILD)/obj/cli/xauth.o $(CRT0_O) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xauth.elf $(CRT0_O) $< $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xauth.elf

$(X11_BIN_DIR)/xhost: $(XBUILD)/obj/cli/xhost.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xhost.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xhost.elf

$(X11_BIN_DIR)/xset: $(XBUILD)/obj/cli/xset.o $(CRT0_O) $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) $(LDSCRIPT)
	@mkdir -p $(dir $@)
	$(RV_CC) $(ULDFLAGS) -o $(XBUILD)/xset.elf $(CRT0_O) $< $(LIBX11_RV) $(LIBXAU_RV) $(LIBC_A) -lgcc
	$(RV_STRIP) -s -o $@ $(XBUILD)/xset.elf

$(X11_BIN_DIR)/startx: $(TOPDIR)/x11/startx.sh
	@mkdir -p $(dir $@) $(ROOTFS_FULL)/usr/bin
	cp $< $@
	chmod 0755 $@
	@ln -sfn ../X11R6/bin/startx $(ROOTFS_FULL)/usr/bin/startx

$(X11_FONTS_MISC)/fonts.dir: $(TOPDIR)/tools/gen_x11_fonts.py $(TOPDIR)/x11/common/font8x16.h
	@mkdir -p $(XBUILD) $(X11_FONTS_MISC)
	$(PYTHON) $(TOPDIR)/tools/gen_x11_fonts.py --header $(TOPDIR)/x11/common/font8x16.h --outdir $(X11_FONTS_MISC)

$(X11_ETC_DIR)/xdm/Xsession: $(TOPDIR)/x11/etc/fs_config $(TOPDIR)/x11/etc/xdm_xsession.sh
	@mkdir -p $(XBUILD) $(X11_ETC_DIR)/fs $(X11_ETC_DIR)/xdm
	cp $(TOPDIR)/x11/etc/fs_config $(X11_ETC_DIR)/fs/config
	chmod 0644 $(X11_ETC_DIR)/fs/config
	cp $(TOPDIR)/x11/etc/xdm_xsession.sh $(X11_ETC_DIR)/xdm/Xsession
	chmod 0755 $(X11_ETC_DIR)/xdm/Xsession

x11-rv32: $(LIBXAU_RV) $(LIBX11_RV) $(LIBXRANDR_RV) \
	$(X11_BIN_DIR)/Xfbdev $(X11_BIN_DIR)/X \
	$(X11_BIN_DIR)/xfs $(X11_BIN_DIR)/xdm \
	$(X11_BIN_DIR)/twm $(X11_BIN_DIR)/xterm \
	$(X11_BIN_DIR)/xrandr $(X11_BIN_DIR)/xsetroot \
	$(X11_BIN_DIR)/xclock $(X11_BIN_DIR)/xinit $(X11_BIN_DIR)/startx \
	$(X11_BIN_DIR)/xauth $(X11_BIN_DIR)/xhost $(X11_BIN_DIR)/xset \
	$(X11_FONTS_MISC)/fonts.dir $(X11_ETC_DIR)/xdm/Xsession

# ---------------------------------------------------------------------------
# Host ASan+UBSan Xfbdev, xfs, xdm, xauth, fonts & libraries (for test-m8-host)
# ---------------------------------------------------------------------------
$(XHBUILD)/obj/xau.o: $(TOPDIR)/x11/libXau/xau.c $(X11_HDRS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(XHBUILD)/obj/xdmauth.o: $(TOPDIR)/x11/libXau/xdmauth.c $(X11_HDRS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(LIBXAU_HOST): $(XHBUILD)/obj/xau.o $(XHBUILD)/obj/xdmauth.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(HOST_AR) rcs $@ $^
	$(HOST_RANLIB) $@

$(XHBUILD)/obj/xlib.o: $(TOPDIR)/x11/libX11/xlib.c $(X11_HDRS) $(TOPDIR)/x11/common/font8x16.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(XHBUILD)/obj/xrandr.o: $(TOPDIR)/x11/libX11/xrandr.c $(X11_HDRS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -c $< -o $@

$(LIBX11_HOST): $(XHBUILD)/obj/xlib.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(HOST_AR) rcs $@ $<
	$(HOST_RANLIB) $@

$(LIBXRANDR_HOST): $(XHBUILD)/obj/xrandr.o
	@mkdir -p $(dir $@)
	rm -f $@
	$(HOST_AR) rcs $@ $<
	$(HOST_RANLIB) $@

$(XHBUILD)/Xfbdev: $(XFBDEV_SRCS) $(X11_HDRS) $(LIBXAU_HOST) $(TOPDIR)/x11/common/font8x16.h $(TOPDIR)/x11/common/xfont.h $(TOPDIR)/x11/common/xdmcp.h $(TOPDIR)/x11/server/xfbdev_internal.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(XFBDEV_SRCS) $(LIBXAU_HOST) -o $@

$(XHBUILD)/xfs: $(XFS_SRCS) $(X11_HDRS) $(TOPDIR)/x11/common/font8x16.h $(TOPDIR)/x11/common/xfont.h
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(XFS_SRCS) -o $@

$(XHBUILD)/xdm: $(XDM_SRCS) $(X11_HDRS) $(LIBX11_HOST) $(LIBXAU_HOST)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $(XDM_SRCS) $(LIBX11_HOST) $(LIBXAU_HOST) -o $@

$(XHBUILD)/xauth: $(TOPDIR)/x11/clients/xauth.c $(X11_HDRS) $(LIBXAU_HOST)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) $< $(LIBXAU_HOST) -o $@

$(XHBUILD)/fonts_misc/.fonts_stamp: $(TOPDIR)/tools/gen_x11_fonts.py $(TOPDIR)/x11/common/font8x16.h
	@mkdir -p $(XHBUILD)/fonts_misc
	$(PYTHON) $(TOPDIR)/tools/gen_x11_fonts.py --header $(TOPDIR)/x11/common/font8x16.h --outdir $(XHBUILD)/fonts_misc
	@touch $@

x11-host: $(XHBUILD)/Xfbdev $(XHBUILD)/xfs $(XHBUILD)/xdm $(XHBUILD)/xauth \
	$(LIBX11_HOST) $(LIBXRANDR_HOST) $(LIBXAU_HOST) $(XHBUILD)/fonts_misc/.fonts_stamp

clean:
	rm -rf $(XBUILD) $(XHBUILD)
