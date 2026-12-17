# PanoBSD Development Milestones (M0–M11)

PanoBSD targets the **Panologic G2 Rev B** (`XC6SLX150-2FGG484`, `50 MHz` SoC, `128 MB` DDR2) first, keeping all hardware build, license, and privacy gates active from **M0** onward.

Commit messages for each milestone follow **ASD-STE100** style (clear, active-voice sentences).

---

## Summary Roadmap

| Milestone | Scope | Primary Specs | Status |
| :--- | :--- | :--- | :--- |
| **M0** | Repo Bootstrap, G2B Gateware Import, Build Rules & Architecture Specs | `SPEC-000`..`SPEC-004` | Complete |
| **M1** | Hazard3 `U_MODE=1`, `RV32IMAC_Zba_Zbb_Zbs` & 32-Entry MIPS-Style Software-Managed TLB RTL | `SPEC-001`, `SPEC-002` | Complete |
| **M2** | Two-Stage Bootloader (`boot_rom` + `panoboot` with SPIFS Config/Kernel/Ramdisk & TFTP) | `SPEC-003` | Complete |
| **M3** | LiteBSD `sys/riscv/` Kernel Bring-Up, `uart0` Console & Memory Disk (`md0` -> `/bin/sh`) | `SPEC-000`..`SPEC-003` | Complete |
| **M4** | DVI/VGA Framebuffer Disconnectable VT100 Console (`/dev/fb0`) & ULPI USB HID (`ukbd0`/`ums0`) | `SPEC-004` | Complete |
| **M5** | Gigabit Ethernet (`if_pano`), BSD TCP/IPv4 Stack, NFS Client & Network Tools | `SPEC-002`, `SPEC-003` | Complete |
| **M6** | USB Mass Storage (`sd0`) over ULPI Host & Persistent 4.4BSD FFS Root Filesystem | `SPEC-003` | Complete |
| **M7** | Audio (`/dev/dsp` via WM8750 + Audio RTL), Dual-Head CH7301C (`DVI1`) & Performance Polish | `SPEC-002`, `SPEC-004` | Complete |
| **M8** | X11 (`Xfbdev` over `/dev/fb0` + `ukbd0`/`ums0`, XRandR, XFS v2/`xfs`, `xauth`/DES, XDMCP/`xdm`, `RENDER`/`XKB`, `twm` & `xterm`) | `SPEC-004` | Complete |
| **M9** | mbedTLS & `/dev/crypto` Hardware Crypto Offload (AES/GHASH/ChaCha20 + OpenSSL Shims for `dc` & `ftp`) | `SPEC-002` | Complete |
| **M10** | USB 2.0 High-Speed (480 Mbps) ULPI Host & Kernel Driver (`PING`/`NYET`, USB2514 `SPLIT`) | `SPEC-002`, `SPEC-003` | Complete (Sim Verified) |
| **M11** | `panobsd-ports` Cross-Build & `opkg` Package Ecosystem (`~/panologic/panobsd-ports`) | `SPEC-003` | Planned |

---

## Detailed Deliverables & Exit Gates

### M0 — Repo Bootstrap, G2B Gateware Import & Architecture Specs
- **Deliverables**: Fork/clone `sergev/LiteBSD` into `panobsd`, copy G2B gateware (`rtl/`), constraints (`constraints/`), stage-1 Boot ROM (`boot/rom/`), simulation models/testbenches (`sim/`), and flash/check tools (`tools/`); author `Makefile.pano`, `tools/check_licenses.py`, `README.md`, `docs/README.md`, `docs/milestones.md`, and `docs/specs/SPEC-000..004`.
- **Exit Gate**: `check-tools`, `check-licenses`, `check-privacy`, `rv32-check`, `boot-rom`, `test-smoke-g2`, `test-caches`, `test-periph`, `test-ddr2`, and `test-panoflash` all pass cleanly.

### M1 — Hazard3 `U_MODE`, `RV32IMAC_Zba_Zbb_Zbs` & MIPS-Style TLB RTL
- **Deliverables**: Enable `U_MODE=1`, `EXTENSION_A=1`, `EXTENSION_ZBA=1`, `EXTENSION_ZBB=1`, and `EXTENSION_ZBS=1` on Hazard3; add clean `hazard3_mmu_tlb.v` (32-entry fully-associative 4 KB single-page TLB + M-mode custom CSRs `0x7C0`–`0x7C7` + `USEG`/`KSEG0`/`KSEG1`/`KSEG2` segmentation + `mstatus.MPRV` data translation) upstream of the PIPT caches and `ahb_interconnect.v`; add custom Icarus + Verilator MMU/trap/atomic/bitmanip tests.
- **Exit Gate**: MMU RTL unit suite passes (`TLBR`/`TLBWI`/`TLBWR`/`TLBP`/ASID/Refill/Invalid/Modified/`MPRV`/U-mode isolation/`LR.W`/`SC.W`/`AMO*`), Verilator boot succeeds, and G2B Xilinx ISE build closes timing with `0` errors.
- **Verified**: `test-m1-mmu`, `test-m1-verilator` (`M1_MMU_PASS`), `test-periph` (including `uart_rx_irq`), `test-caches`, `test-ddr2`, `test-smoke-g2`, `test-panoflash`, `check-licenses`, and `check-privacy` pass; Xilinx ISE `gateware-g2` closes timing with `Timing errors: 0, Score: 0` (`19.741 ns` / `50.656 MHz`, `36,136` Slice LUTs, `16,607` Slice Registers, `43` `RAMB16BWER` + `3` `RAMB8BWER`).

### M2 — Two-Stage Bootloader (`boot_rom` + `panoboot`)
- **Deliverables**: Keep the 16 KB Boot SRAM ROM for DDR2 calibration, `panoflash.py` recovery, and loading `panoboot` from SPI flash. Implement stage-2 `panoboot` supporting interactive UART/display prompts, persistent LittleFS boot config (`/boot/boot.cfg`), loading ELF32 kernels + `md0` ramdisks from SPIFS (`/boot/`), and **TFTP** booting over Gigabit Ethernet.
- **Exit Gate**: Verilator and live G2B hardware boot `panoboot`, load persistent config + ELF32 kernel + ramdisk from SPIFS and TFTP cleanly.
- **Verified**: `panoboot.ptfw` (`33,727 B` / `256 KB` slot), `test-panoboot-host` (ASan+UBSan), `test-m2-verilator` (`M2_KERNEL_BOOT_PASS`), `test-panoflash`, and live G2B hardware tests (`panoflash.py` flash, `panotool.py` UDP `:5054` info/console/format/upload persistence across reboot, RFC 1350 TFTP download, and `boot spifs` ELF32 `KSEG0` kernel handoff) all pass.

### M3 — LiteBSD `sys/riscv/` Kernel & Userland (`md0` -> `/bin/sh`)
- **Deliverables**: Port LiteBSD machine-dependent layer (`sys/riscv/riscv/`: `locore.S`, `machdep.c`, `pmap.c`, `trap.c`, `vm_machdep.c`, `clock.c`, `autoconf.c`, `conf.c`, `cons.c`, `mem.c`, `sys_machdep.c`, `sysctl.c`, plus `uart_pano.c`, `md_pano.c`), config/build integration, static RV32 `ilp32` ELF32 C runtime/syscalls/libc, and `md0` initial ramdisk FFS image with `/sbin/init`, `/usr/libexec/getty`, `/bin/sh`, and core BSD utilities.
- **Exit Gate**: Full LiteBSD multi-process boot (`init` -> `fork`/`execve`/`wait4`/pipes/MMU page faults/CoW) reaches interactive `/bin/sh` prompt on `uart0` in Verilator and on live G2B.
- **Verified**: `kernel` (`build/vmunix.elf`: `text=200668`, `data=10144`, `bss=21608`; `build/vmunix.strip`: `215,172 B`), `userland` (`crt0.o`, `libc.a`, `libutil.a`, `/sbin/init`, `/usr/libexec/getty`, `/bin/sh`, 14 utilities), `ramdisk` (`1536 kbytes` FFS passing `ufstool --check`), `test-m3-kernel-verilator` (`VERILATOR M3 KERNEL SMOKE PASS`), `test-m3-shell-verilator` (`VERILATOR M3 SHELL PASS` with `/etc/rc`, `echo ... | cat` pipe, `ls /bin`, `uname -s`), live G2B SPIFS `/boot/{vmunix,ramdisk.fs,boot.cfg}` upload/ls verification, plus `test-m1-verilator`, `test-m2-verilator`, `check-licenses`, and `check-privacy` all pass.

### M4 — DVI/VGA Framebuffer Disconnectable Console & USB HID (`ukbd0`/`ums0`)
- **Deliverables**: Framebuffer driver `/dev/fb0` (`sys/riscv/dev/fb_pano.c`, `sys/riscv/include/fbio.h`: EDID/CH7301C modes, 2D blitter `FillRect`/`CopyRect`, `64x64` hardware cursor, uncached `mmap`), disconnectable VT100 terminal emulator on `/dev/ttyv0` (`KDSETMODE` `KD_TEXT`/`KD_GRAPHICS` with backing cell grid), and ULPI USB host driver (`sys/riscv/dev/usb_ulpi_pano.c`, `sys/riscv/include/hidio.h`) for USB2514 hub + composite USB HID keyboard (`ukbd0`) and wheel mouse (`ums0`).
- **Exit Gate**: Interactive BSD shell session works locally on G2B HDMI/VGA monitor with USB keyboard input, hardware-scrolled VT100 text, and `ums0` / `/dev/fb0` verification tests.
- **Verified**: `kernel` (`build/vmunix.elf`: `text=216384`, `data=10372`, `bss=75144`; `build/vmunix.strip`: `231,784 B`), `ramdisk` (`1536 kbytes` FFS with `/usr/bin/fbtest` and `/dev/{fb0,ttyv0,ukbd0,ums0}` passing `ufstool --check`), `test-m4-verilator` (`VERILATOR M4 FB+HID PASS`, `M4_FB_HID_PASS` exercising `mmap`, `FBIO_BLIT_FILL`, `FBIO_BLIT_COPY`, `FBIO_CURSOR_*`, `KDSETMODE`, `/dev/ums0`, `/dev/ukbd0`), live G2B SPIFS `/boot/{vmunix,ramdisk.fs,boot.cfg}` upload/ls verification, plus `test-m1-verilator`, `test-m2-verilator`, `test-m3-kernel-verilator`, `test-m3-shell-verilator`, `check-licenses`, and `check-privacy` all pass.

### M5 — Gigabit Ethernet (`if_pano`), BSD TCP/IPv4, NFS Client & Network Tools
- **Deliverables**: Native BSD `if_pano` Ethernet + MDIO driver for `eth_mac.v` (`1000/100/10 Mbps`), full 4.4BSD TCP/IPv4 stack (`-DINET`), kernel NFS client (`-DNFS`), `librpc.a` + `libc` net resolvers, and userland tools (`ifconfig`, `ping`, `mount`, `mount_nfs`, `route`, `dhclient`, `telnetd`, `nettest`).
- **Exit Gate**: Kernel attaches `pano0`, configures `lo0` and `pano0` via BSD ioctls, passes TCP/UDP loopback verification in Verilator, and mounts/connects on live G2B hardware.
- **Verified**: `kernel` (`build/vmunix.elf`: `text=375556`, `data=13624`, `bss=87288`; `build/vmunix.strip`: `394,780 B`) with aligned `if_pano` RX mbufs, `MIE_MEIE` IPL masking in `trap.c`, `machdep.bootargs` sysctl, and fixed `#!` `execve` script execution; `userland` (`libc.a` net resolvers, `librpc.a`, `/sbin/{ifconfig,ping,mount,mount_nfs,route,dhclient}`, `/usr/libexec/telnetd`, `/usr/bin/{nettest,bootargs}`, `/bin/test`), optional `dhcp=1`/`telnetd=1` startup in `/etc/rc`, default-`NFSMNT_RESVPORT` `mount_nfs`, `test-m5-verilator` (`VERILATOR M5 NET PASS` with `pano0` attach, `M5_NET_PASS`, `lo0 127.0.0.1`, RFC 5737 `pano0 192.0.2.20`), plus live G2B hardware confirmation (`nettest`, `dhclient`, `ifconfig`, `ping`, `telnetd`, `mount_nfs`), `check-licenses`, and `check-privacy` pass.

### M6 — USB Mass Storage (`sd0`) & Persistent FFS Root
- **Deliverables**: BBB SCSI USB Mass Storage class driver (`sd0`) over the ULPI host, BSD disklabel/slice probing, and native read/write 4.4BSD FFS root/usr/swap filesystem on USB flash/SSD.
- **Exit Gate**: G2B boots kernel from SPIFS/TFTP and mounts read/write FFS `/` on `sd0a` cleanly across reboots.
- **Verified**: `kernel` with ULPI MSC BBB enumeration, on-demand hub port rescan (`ulpi_msc_rescan`) for USB flash hot-plug, `sd_usb_pano` (`sd0`/`sd1`, MBR + raw FFS detection, `bootargs` `root=sd0*`), and `root_devname` propagation so `/sbin/mount -u -w /` remounts `/` read/write; `ramdisk` (`2560 kbytes`, `99 files, 565 used, 46 free`, passing `ufstool --check` with `/bin/{df,test}`, `/sbin/{umount,newfs,fsck,fsck_ffs,fdisk,swapon}`, `/usr/bin/{sdtest,bootargs}`, `/dev/{r,}sd{0,1}[a-d]`), `make usb-root` (`tools/mkusb_root.py` generating `build/panobsd_usb.img` with `sd0a` FFS + `sd0b` swap), `test-m6-verilator` (`VERILATOR M6 SD+FFS PASS` exercising read/write `/`, `/sbin/fdisk -i`, `DIOCGETPART`, `newfs`, `#!` `/sbin/fsck`, persistent FFS `mount`/`umount`, and `df`), `test-m4-verilator` (`VERILATOR M4 FB+HID PASS`), `test-m5-verilator`, plus live G2B hardware confirmation (`sdtest`, `fbtest`), `check-licenses`, and `check-privacy` pass.

### M7 — Audio (`/dev/dsp`), Dual-Head CH7301C & Performance Polish
- **Deliverables**: `WM8750` `/dev/dsp` and `/dev/mixer` OSS audio driver (`sys/riscv/dev/audio_pano.c`, `sys/riscv/include/soundcard.h`) backed by `rtl/audio/audio_i2s_dma.v`, `rtl/boards/g2/g2_audio_clkgen.v`, and `ARB_AUD` DDR2 arbitration (`VID0 > VID1 > AUD > BLIT > DCACHE > ICACHE`); secondary micro-HDMI `DVI1` head (`DUAL_HEAD=1`) with `FBIOGET_HEAD_INFO` / `FBIOSET_HEAD_MODE` mirror/off/extend control (`fbhead`, `Xfbdev -head1 mirror|off|extend`); userland `/usr/bin/{audtest,mixer,fbhead}`; and performance polish (4-word unrolled `bcopy`/`memcpy`/`bzero`/`memset` in `sys/riscv/riscv/locore.S`, 32-bit paired-pixel cell rendering and async hardware scroll fill/copy in `fb_pano.c`).
- **Exit Gate**: Audio I2S DMA RTL unit tests, full-SoC Verilator audio + dual-head boot/verification, Yosys G2B synthesis, ramdisk/USB build, and license/privacy hygiene checks pass.
- **Verified**: `test-m7-audio` (`PASS: tb_audio_i2s_dma high_bursts=268, bclk_edges=6784, lrc_edges=106`), `test-m7-verilator` (`VERILATOR M7 AUDIO+DUALHEAD PASS (bclk_edges=356310 lrc_edges=5568 dat_ones=396256)` with `audtest: frames=2784 irq=1 underruns=0 peak=(12000,10000) wm8750=sim`, `M7_AUDIO_PASS`, `M7_DUALHEAD_PASS`, `M4_FB_HID_PASS`), `test-m1-mmu`, `test-caches`, `test-periph`, `test-smoke-g2`, `test-ddr2`, `test-m2-verilator`, `test-m3-kernel-verilator`, `test-m8-host`, `soc-g2-synth` (`56,566` cells), `usb-root-full`, `check-licenses` (`104` files), and `check-privacy` (`9,698` files) pass cleanly.

### M8 — X11 (`Xfbdev`, XRandR, XFS, `xauth`/DES, XDMCP, `xdm`, `RENDER`, `twm` & `xterm`)
- **Deliverables**:
  - `Xfbdev` X11R6 server (`X -> Xfbdev`) over `/dev/fb0` (`KDSETMODE`, `EDID`, `FBIOSET_MODE`, `mmap`, `FBIO_BLIT_FILL`/`FBIO_BLIT_COPY`, `64x64` hardware cursor) and `/dev/ukbd0` + `/dev/ums0`, supporting default `16bpp` (`RGB565`) plus `-depth 24|32` (`XRGB8888`), `/tmp/.X11-unix/X<N>` and TCP `6000+N`.
  - Protocol extensions: `RANDR` (`XRRSetScreenConfig` live switching), `BIG-REQUESTS` (`>64 KB` payloads), `RENDER` v0.11 (`PictOpClear/Src/Over/In/Atop` Porter-Duff alpha compositing, trapezoids, `GlyphSet` glyph compositing for modern Cairo/Xft/GTK/Qt clients), and `XKEYBOARD` v1.0.
  - Fonts: local BDF/PCF parser (`xfont_bdf_pcf.c`) + `fonts.dir`/`fonts.alias`, built-in `8x16` `fixed` & `cursor` fallback, XFS v2 TCP client (`-fp tcp/<host>:7100`, `X_SetFontPath`/`X_GetFontPath` + `xset`), bundled `/usr/X11R6/lib/X11/fonts/misc/` (`6x13.bdf`, `8x16.bdf`, `9x15.bdf`, `cursor.bdf`), and standalone `xfs` daemon (`/etc/X11/fs/config`).
  - Authentication & access control: `libXau.a` (`~/.Xauthority`/`$XAUTHORITY`), `MIT-MAGIC-COOKIE-1`, FIPS-46 DES `XDM-AUTHORIZATION-1` CBC wrap/unwrap with replay cache, `xauth` & `xhost` CLIs, `Xfbdev -auth`, and auto-cookie `startx`.
  - XDMCP & display manager: full UDP 177 XDMCP client in `Xfbdev` (`-query`, `-broadcast`, `-indirect`, `-port`, `-from`, `-once`, KeepAlive & session reset loop), plus standalone `xdm` daemon (local graphical `getpwnam`+`crypt` greeter + remote XDMCP UDP responder + `/etc/X11/xdm/Xsession`).
  - Client libraries & programs: `libX11.a`, `libXrandr.a`, `libXau.a`, `twm`, `xterm` (VT100/ANSI over `/dev/ptyp*`), `xrandr`, `xsetroot`, `xclock`, `xinit`, `startx` (`/usr/bin/startx`), `xauth`, `xhost`, and `xset`.
- **Exit Gate**: Host ASan+UBSan+LSan X11 wire-protocol, XFS v2, Xauth/DES anti-replay, XDMCP, RENDER/XKB/BIG-REQUESTS, and XRandR suites pass; full RV32 X11 stack cross-compiles into `panobsd_usb.img`.
- **Verified**: `make -f Makefile.pano test-m8-host` passes cleanly under ASan+UBSan+LSan (`PASS: test_m8_x11_host (primitives + WM reparent + XRandR 800x600->1024x768)` and `PASS: test_m8_net_host` covering DES/`libXau`, `MIT-MAGIC-COOKIE-1`, `XDM-AUTHORIZATION-1` anti-replay, `xhost`, live `xfs` + XFS v2 `6x13`, live `xdm` XDMCP handshake, `BIG-REQUESTS`, `RENDER`, and `XKEYBOARD`); `make -f Makefile.pano x11 usb-root-full` builds stripped RV32 binaries into `/usr/X11R6/bin/` (`Xfbdev` `105 KB`, `xdm` `121 KB`, `xclock` `81 KB`, `twm` `73 KB`, `xterm` `73 KB`, `xrandr` `69 KB`, `xsetroot` `69 KB`, `xhost` `69 KB`, `xset` `69 KB`, `xauth` `57 KB`, `xfs` `53 KB`, `xinit` `41 KB`) and `build/panobsd_usb.img` (`385 MiB`, `381` files, `0.0%` fragmentation) with `check-licenses` and `check-privacy` clean.

### M9 — mbedTLS & `/dev/crypto` Hardware Crypto Offload
- **Deliverables**: Kernel `/dev/crypto` driver (`sys/riscv/dev/crypto_pano.c`, cdev major `23`) exposing `rtl/crypto/crypto_accel.v` (`0xB000_8000`, `PTCR` ID `0x50544352`: AES-128/256 ECB, AES-GCM, GHASH, ChaCha20, RNG) safely to U-mode processes; vendored Mbed TLS 3.6.3 (`libmbedtls.a`) with hardware ALT offload (`panobsd_hw_alt.c`, `panobsd_platform.c`) and automatic SW fallback; OpenSSL compatibility shims (`libcrypto.a`, `libssl.a`, `<openssl/{bn,err,ssl,x509v3}.h>`) unblocking `usr.bin/dc` (`BIGNUM`) and `usr.bin/ftp` HTTPS; `/usr/bin/cryptotest`.
- **Exit Gate**: Host ASan+UBSan+LSan crypto, `BN_*`, and live TLS loopback handshake tests pass; full-SoC Verilator `/dev/crypto` test passes; `dc` and `ftp` cross-compile cleanly into `panobsd_usb.img`.
- **Verified**: `make -f Makefile.pano test-m9-host` passes cleanly under ASan+UBSan+LSan (`HOST M9 CRYPTO+BN+TLS PASS`: AES-128/256 ECB & GCM, tag tamper rejection, ChaCha20, PSA RNG, stack/heap `BN_*` arithmetic/exp/dec formatting, and live `socketpair` TLS 1.3 handshake with X.509 SAN & CN extraction); `make -f Makefile.pano test-m9-verilator` (`VERILATOR M9 CRYPTO PASS`, `crypto0 at 0xb0008000 (PTCR caps=0xf)`, `/usr/bin/cryptotest` `M9_CRYPTO_PASS`); `userland-full usb-root-full` builds stripped RV32 `/usr/bin/dc` and `/usr/bin/ftp`.

### M10 — USB 2.0 High-Speed (480 Mbps) ULPI Host & Kernel Driver
- **Deliverables**: Extend `rtl/usb/ulpi_usb_host.v` (backed by `2x` `dp_bram_256x32_cdc.v` `RAMB16BWER` buffers) for SMSC USB3300 High-Speed (`480 Mbps`) alongside backward-compatible Full/Low-Speed mode: 512-byte TX/RX packet buffers (`0x400`/`0x800`), hardware HS Chirp K/J reset handshake (`CHIRP_GO`), 125 µs microframe SOFs, `PING`/`NYET` bulk-OUT flow control, and `SSPLIT`/`CSPLIT` USB2514 hub Transaction Translator split transactions for downstream FS/LS HID devices; extend `sys/riscv/dev/usb_ulpi_pano.c` for HS enumeration, 512-byte `sd0` bulk transfers, `PING`/`NYET`, and FS/LS split scheduling.
- **Exit Gate**: Legacy FS/LS (`tb_ulpi_usb_host`), HS/SPLIT (`tb_ulpi_usb_hs`), full-SoC Verilator HS hub+MSC+HID (`test-m10-verilator`), and Yosys G2B synthesis (`soc-g2-synth`) pass cleanly; live G2B hardware validation pending.
- **Verified**: `make -f Makefile.pano test-m10-ulpi` (`PASS tb_ulpi_usb_host` and `PASS tb_ulpi_usb_hs` covering Chirp timeout FS fallback, Chirp K-J handshake, µSOFs, 512 B `OUT`/`NYET`, `PING` `NAK`/`ACK`, 512 B `IN`+CRC-16, bad-CRC rejection, and `SSPLIT`/`CSPLIT` `NYET`/`DATA0` without host `ACK`); `make -f Makefile.pano test-m10-verilator` (`VERILATOR M10 USB HS PASS` with `ulpi0 ... (PHY 0x0424, HS 480M)`, `umass0: ... in=0x81(512) out=0x02(512)`, `ukbd/ums` over `SSPLIT`/`CSPLIT`, `sd0: PanoBSD HS USB Disk`, and 1024 B/512 B `dd` `/dev/rsd0` write+readback exercising `NYET`/`PING`); `make -f Makefile.pano soc-g2-synth` (`55,222` cells, `47 RAMB16BWER`); `usb-root-full`, `check-licenses`, and `check-privacy` pass. Live G2B hardware test pending.

### M11 — `panobsd-ports` Cross-Build & `opkg` Package Ecosystem
- **Deliverables**: Cross-compilation and `opkg` packaging support in `~/panologic/panobsd-ports` for PanoBSD RV32 `ilp32` (`sysroot` headers/libraries, `bmake` / `pkg` integration, verified third-party packages installable via `opkg`).
