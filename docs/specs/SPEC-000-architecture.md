# SPEC-000: PanoBSD System Architecture

## 1. Overview
PanoBSD ports **4.4BSD-Lite2** (`sergev/LiteBSD`) to the **Panologic G2 Rev B** thin client FPGA platform (`XC6SLX150-2FGG484`), replacing the bare-metal PanoVNC firmware while reusing the proven PanoVNC gateware peripherals, DDR2 memory controller, and recovery tooling.

## 2. Target Hardware Envelope (G2 Rev B)
- **FPGA**: Xilinx Spartan-6 `XC6SLX150-2FGG484`
- **CPU Core**: Hazard3 RV32 (`50 MHz` system clock)
- **DRAM**: `128 MB` Dual-Bank DDR2 (`64 MB` Bank A + `64 MB` Bank B lockstep, `100 MHz` DDR2 / `50 MHz` bus)
- **Flash**: `16 MB` SPI Flash (MultiBoot-safe partitioning; user SPIFS region for boot configuration, kernel ELF, and initial ramdisk only)
- **On-Chip Cache / SRAM**: `16 KB` PIPT I-Cache, `8 KB` PIPT Write-Through D-Cache, `16 KB` Boot SRAM ROM, `16 KB` Zero-Wait Scratchpad SRAM
- **Peripherals**: Debug UART (`115200 8N1`), Timer/IRQ controller, GPIO + RGB PWM LED, Chrontel `CH7301C` DVI/VGA Scanout + 2D Blitter + `64x64` HW Cursor, SMSC `USB3300` ULPI USB 2.0 Host (`USB2514` 4-port hub), Marvell `88E1119R` `10/100/1000 Mbps` GMII/MII Ethernet MAC, `secworks` AES/ChaCha20 crypto accelerator

## 3. CPU ISA, Privilege & Userland ABI
- **Privilege Split**:
  - **Kernel (`vmunix`)**: Runs in RISC-V **M-mode** with access to all machine CSRs, custom TLB CSRs (`0x7C0`–`0x7C7`), `KSEG0`/`KSEG1`/`KSEG2`, and physical MMIO.
  - **Userland (`init`, `sh`, BSD utilities, X11)**: Runs strictly in RISC-V **U-mode** inside `USEG` (`0x0000_0000`–`0x7FFF_FFFF`). Any U-mode access to CSRs or `VA >= 0x8000_0000` traps cleanly to M-mode.
- **Target ISA**: `-march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32` (Hazard3 `U_MODE=1`, `EXTENSION_A=1`, `EXTENSION_C=1`, `EXTENSION_M=1`, `EXTENSION_ZBA=1`, `EXTENSION_ZBB=1`, `EXTENSION_ZBS=1`).
- **Floating Point**: Soft-float (`ilp32`) using GCC `rv32imac/ilp32` multilibs.
- **Binary Format**: Static **ELF32** (`ET_EXEC`) linked in `USEG` (e.g., text starting at `0x0001_0000` / `0x0040_0000`, guard page at `0x0000_0000`, stack growing down below `0x7FFF_0000`).

## 4. Repository Organization & Hygiene
- **Upstream BSD Sources** (`sys/`, `bin/`, `sbin/`, `lib/`, `libexec/`, `usr.bin/`, `usr.sbin/`, `share/`, `etc/`, `include/`, `contrib/`, `games/`): 3-Clause BSD license preserved; RISC-V port lives in `sys/riscv/` plus userland arch support.
- **Hardware & Tooling** (`rtl/`, `constraints/`, `boot/`, `sim/`, `tools/`): Controlled by `Makefile.pano`, verified by `tools/check_licenses.py` (`GPL-3.0-or-later` on first-party PanoBSD files, skipping `third_party/`), and `tools/check_privacy.py` (RFC 5737 `192.0.2.0/24` addresses only; no private LAN IPs or real hardware MACs committed).
