# PanoBSD

**PanoBSD** is a **4.4BSD-Lite2** (**LiteBSD**) operating system port to the **Hazard3 RISC-V** core running a unified RV32 `vmunix` kernel across the **Panologic** thin client family: **G2 Rev B** (`XC6SLX150-2FGG484`, primary), **G1** (`XC3S1600E-5FGG320C`, supported), and partial/planned **G2 Rev C** (`XC6SLX100-2FGG484`). The kernel runs in RISC-V **M-mode**, user processes run in **U-mode**, and a custom MIPS-style software-managed TLB translates virtual addresses.

## Hardware Target Status

| Target | FPGA & `SYS_ID` | Hardware Envelope | Status |
| :--- | :--- | :--- | :--- |
| **G2 Rev B** | `XC6SLX150-2FGG484` (`0x5056_0101`) | `50 MHz` SoC, `128 MB` Dual-Bank DDR2 (`100 MHz` CK / `200 MT/s`, `800 MB/s` peak), `16 MB` SPI Flash (MultiBoot + `6.25 MB` SPIFS), GbE (`88E1119R`), Dual-Head `CH7301C` DVI/VGA + 2D blitter/cursor, `USB3300` ULPI USB 2.0 HS (`480 Mbps`), `WM8750` audio, HW crypto (`/dev/crypto`) | **Sim & Hardware Verified** (`Timing errors: 0, Score: 0`, `43,053` LUTs / `46%`, `148/268` `RAMB16BWER`; `100 MHz` DDR2 bitstream sim + timing verified, live G2B soak pending) |
| **G1** | `XC3S1600E-5FGG320C` (`0x5056_0001`) | `25 MHz` SoC, `32 MB` Mobile LPDDR (`50 MHz` DDR), `1 MB` M25P80 (also verified on `4 MB` Macronix `MX25L3233F`), `10/100 Mbps` MII Ethernet (`KSZ8721BL`), Single-Head VGA (`THS8135` + `ICS307M`, `640x480x8` EDID), `ISP1760BE` USB 2.0 Host (HID + MSC `sd0`); audio & HW crypto omitted | **Sim & Hardware Verified** (`Timing errors: 0, Score: 0`, `21,347` 4-LUTs / `72%`, `29/36` `RAMB16`; verified on live G1 with SPI cold boot, UART console, TFTP kernel + `md0` ramdisk, and NFSv3/v2 diskless root) |
| **G2 Rev C** | `XC6SLX100-2FGG484` (`0x5056_0102`) | `50 MHz` SoC envelope, `128 MB` DDR2, `8 MB` SPI Flash (`64 KB` sectors) | **Partial / Planned** (`SYS_ID_G2C` / `BOARD_IS_G2C()`, 8 MB MultiBoot flash slot constants, and `panoflash.py`/`panotool.py` support exist; `XC6SLX100` `Makefile.pano` target, UCF floorplan, 8 MB SPIFS sizing, timing closure, and hardware bringup are not yet implemented) |

## Milestone Status

| Milestone | Scope | Status |
| :--- | :--- | :--- |
| **M0** | Repo Bootstrap, G2B Gateware Import, Build Rules & Architecture Specs | Complete (Sim Verified) |
| **M1** | Hazard3 `U_MODE`, `RV32IMAC_Zba_Zbb_Zbs` & 32-Entry Software-Managed TLB RTL | Complete (Sim & Timing Verified) |
| **M2** | Two-Stage Boot (`boot_rom` + `panoboot` with SPIFS & TFTP Boot) | Complete (Sim & Hardware Verified) |
| **M3** | LiteBSD `sys/riscv/` Kernel Bring-Up, UART Console & Memory Disk (`md0`) | Complete (Sim & Hardware Verified) |
| **M4** | DVI/VGA Framebuffer Disconnectable VT100 Console (`/dev/fb0`) & USB HID (`ukbd0`/`ums0`) | Complete (Sim & Hardware Verified) |
| **M5** | Gigabit Ethernet (`if_pano`), BSD TCP/IPv4, NFS Client & Network Tools | Complete (Sim & Hardware Verified) |
| **M6** | USB Mass Storage (`sd0`) & Persistent 4.4BSD FFS Root Filesystem | Complete (Sim & Hardware Verified) |
| **M7** | Audio (`/dev/dsp`), Dual-Head CH7301C (`DVI1`) & Performance Polish | Complete (Sim Verified) |
| **M8** | X11 (`Xfbdev`, XRandR, XFS, `xauth`/DES, XDMCP/`xdm`, `RENDER`, `twm` & `xterm`) | Complete (Sim Verified) |
| **M9** | mbedTLS & `/dev/crypto` Hardware Crypto Offload (`dc` & `ftp` HTTPS) | Complete (Sim Verified) |
| **M10** | USB 2.0 High-Speed (480 Mbps) ULPI Host & Kernel Driver (`PING`/`NYET`, USB2514 `SPLIT`) | Complete (Sim Verified) |
| **M11** | `panobsd-ports` Cross-Build & `opkg` Package Ecosystem | Complete (Sim Verified) |

See [docs/milestones.md](docs/milestones.md) for milestone details.

---

## Features

- **CPU & MMU**: Hazard3 runs `RV32IMAC` with bitmanip (`Zba`/`Zbb`/`Zbs`), M-mode kernel, U-mode processes, and a 32-entry MIPS-style software-managed TLB.
- **Two-Stage Boot & Storage**: The Boot ROM calibrates DRAM (`128 MB` `100 MHz` CK / `200 MT/s` DDR2 on G2B, `32 MB` `50 MHz` LPDDR on G1) and loads `panoboot` (`panoboot` on G2B, `panoboot-g1` on G1). SPI flash holds boot settings (and, on G2B, a `6.25 MB` LittleFS SPIFS `/boot/` volume for kernel and initial `md0` ramdisk), while TFTP, USB mass storage (`sd0`), and NFS diskless root (`root=nfs nfsroot=<ip>:/path`) provide network and persistent 4.4BSD FFS filesystems.
- **Consoles**: Interactive access uses the debug UART, a disconnectable blitter-accelerated mirrored `640x480` paletted `8bpp` DVI/VGA VT100 framebuffer console with USB HID keyboard and mouse, and `telnetd` over Ethernet.
- **Networking & Graphics**: `if_pano` drives Gigabit Ethernet (`88E1119R`) on G2B and `10/100 Mbps` MII Ethernet (`KSZ8721BL`) on G1 with the 4.4BSD TCP/IPv4 stack, `dhclient`, and the NFS client. A memory-mappable `/dev/fb0` device (dual-head `CH7301C` with 2D blitter and hardware cursor on G2B, single-head `THS8135` VGA on G1) supports X11.
- **USB 2.0**: On G2B, the ULPI host drives the SMSC USB3300 PHY and USB2514 hub at `480 Mbps` High-Speed with hardware chirp negotiation, 512-byte BRAM packet buffers, `PING`/`NYET` flow control, and `SSPLIT`/`CSPLIT` support for Full/Low-Speed HID devices. On G1, the driver operates the onboard NXP `ISP1760BE` host controller for USB HID (`ukbd0`/`ums0`) and mass storage (`sd0`).
- **Hardware Crypto & TLS**: Kernel `/dev/crypto` offloads AES, GCM, GHASH, and ChaCha20 to hardware for Mbed TLS 3.6.3 and OpenSSL compatibility shims used by `dc` and `ftp` HTTPS.
- **Packages & Ports**: Native `/usr/bin/opkg` installs and removes `riscv32` packages cross-built by `panobsd-ports` (`86/90` ports packaged with `Packages.gz` index).

---

## Building & Verification

```sh
# 1. Verify toolchain, licenses, privacy hygiene & compiler
make -f Makefile.pano check-tools check-licenses check-privacy rv32-check

# 2. Build kernel, userland, ramdisk, bootloaders (G2B & G1) & bootable USB FFS image
make -f Makefile.pano boot-rom panoboot panoboot-g1 kernel userland ramdisk usb-root

# 3. Run M0–M11 RTL, MMU, Bootloader, G1, BSD Kernel, Audio, X11, Crypto, opkg & tool tests
make -f Makefile.pano test-panoboot-host test-nfs-boot-host test-m1-mmu test-m1-verilator test-m2-verilator test-m3-kernel-verilator test-m3-shell-verilator test-m4-verilator test-m5-verilator test-m6-verilator test-m7-audio test-m7-verilator test-m8-host test-m9-host test-m9-verilator test-m10-ulpi test-m10-verilator test-m11-verilator test-g1-boot-verilator test-g1-kernel-verilator test-smoke-g2 test-caches test-periph test-ddr2 test-lpddr test-panoflash

# 4. Build gateware (Yosys + Xilinx ISE 14.7)
make -f Makefile.pano gateware-g2
make -f Makefile.pano gateware-g1
```

Browse the full documentation in [docs/README.md](docs/README.md).

---

## License

PanoBSD combines multiple open-source components:

- **LiteBSD / 4.4BSD-Lite2 OS (`sys/`, `bin/`, `sbin/`, `lib/`, `usr.*`)**: **3-Clause BSD License**. See [COPYRIGHT](COPYRIGHT).
- **PanoBSD Gateware, Bootloader, Constraints & Tools (`rtl/`, `boot/`, `constraints/`, `sim/`, `tools/`)**: **GNU GPL v3.0 or later** (`GPL-3.0-or-later`). See [LICENSE.GPL3](LICENSE.GPL3).
- **Hazard3 CPU Core (`rtl/third_party/hazard3/`)**: **Apache-2.0**. See [rtl/third_party/hazard3/LICENSE](rtl/third_party/hazard3/LICENSE).
