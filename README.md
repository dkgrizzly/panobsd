# PanoBSD

**PanoBSD** is a **4.4BSD-Lite2** (**LiteBSD**) operating system port to the **Hazard3 RISC-V** core on **Panologic G2 Rev B** (`XC6SLX150-2FGG484`) hardware. The kernel runs in RISC-V **M-mode**, user processes run in **U-mode**, and a custom MIPS-style software-managed TLB translates virtual addresses.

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
- **Two-Stage Boot & Storage**: The 16 KB Boot ROM calibrates 128 MB DDR2 and loads `panoboot`. SPI flash holds boot settings, the kernel ELF, and an initial `md0` ramdisk, while USB mass storage (`sd0`) and NFS diskless root (`root=nfs nfsroot=<ip>:/path`) provide 4.4BSD FFS and network filesystems.
- **Consoles**: Interactive access uses the debug UART, a disconnectable blitter-accelerated mirrored `640x480` paletted `8bpp` DVI/VGA VT100 framebuffer console with USB HID keyboard and mouse, and `telnetd` over Ethernet.
- **Networking & Graphics**: Gigabit Ethernet runs the 4.4BSD TCP/IPv4 stack, `dhclient`, and the NFS client. A memory-mappable `/dev/fb0` device with 2D blitter and hardware cursor ioctls prepares the system for X11.
- **USB 2.0 High-Speed**: The ULPI host drives the SMSC USB3300 PHY and USB2514 hub at 480 Mbps with hardware chirp negotiation, 512-byte BRAM packet buffers, `PING`/`NYET` flow control, and `SSPLIT`/`CSPLIT` support for Full/Low-Speed HID devices.
- **Hardware Crypto & TLS**: Kernel `/dev/crypto` offloads AES, GCM, GHASH, and ChaCha20 to hardware for Mbed TLS 3.6.3 and OpenSSL compatibility shims used by `dc` and `ftp` HTTPS.
- **Packages & Ports**: Native `/usr/bin/opkg` installs and removes `riscv32` packages cross-built by `panobsd-ports` (`86/90` ports packaged with `Packages.gz` index).

---

## Building & Verification

```sh
# 1. Verify toolchain, licenses, privacy hygiene & compiler
make -f Makefile.pano check-tools check-licenses check-privacy rv32-check

# 2. Build kernel, userland, ramdisk & bootable USB FFS image
make -f Makefile.pano boot-rom panoboot kernel userland ramdisk usb-root

# 3. Run M0–M11 RTL, MMU, Bootloader, BSD Kernel, Audio, X11, Crypto, opkg & tool tests
make -f Makefile.pano test-panoboot-host test-nfs-boot-host test-m1-mmu test-m1-verilator test-m2-verilator test-m3-kernel-verilator test-m3-shell-verilator test-m4-verilator test-m5-verilator test-m6-verilator test-m7-audio test-m7-verilator test-m8-host test-m9-host test-m9-verilator test-m10-ulpi test-m10-verilator test-m11-verilator test-smoke-g2 test-caches test-periph test-ddr2 test-panoflash

# 4. Build G2 Rev B gateware (Yosys + Xilinx ISE 14.7)
make -f Makefile.pano gateware-g2
```

Browse the full documentation in [docs/README.md](docs/README.md).

---

## License

PanoBSD combines multiple open-source components:

- **LiteBSD / 4.4BSD-Lite2 OS (`sys/`, `bin/`, `sbin/`, `lib/`, `usr.*`)**: **3-Clause BSD License**. See [COPYRIGHT](COPYRIGHT).
- **PanoBSD Gateware, Bootloader, Constraints & Tools (`rtl/`, `boot/`, `constraints/`, `sim/`, `tools/`)**: **GNU GPL v3.0 or later** (`GPL-3.0-or-later`). See [LICENSE.GPL3](LICENSE.GPL3).
- **Hazard3 CPU Core (`rtl/third_party/hazard3/`)**: **Apache-2.0**. See [rtl/third_party/hazard3/LICENSE](rtl/third_party/hazard3/LICENSE).
