# SPEC-000: PanoBSD System Architecture

## 1. Overview
PanoBSD ports **4.4BSD-Lite2** (`sergev/LiteBSD`) to the **Panologic** thin client FPGA family using a unified RV32 `vmunix` kernel, replacing the bare-metal PanoVNC firmware while reusing the proven gateware peripherals, DRAM controllers, and recovery tooling:
- **Panologic G2 Rev B** (`XC6SLX150-2FGG484`, `SYS_ID 0x5056_0101`): Primary target (sim & hardware verified).
- **Panologic G1** (`XC3S1600E-5FGG320C`, `SYS_ID 0x5056_0001`): Supported target (sim & hardware verified).
- **Panologic G2 Rev C** (`XC6SLX100-2FGG484`, `SYS_ID 0x5056_0102`): Partial / planned target (ID, flash slot constants, and host tools present; FPGA build target, UCF floorplan, and hardware bringup pending).

## 2. Target Hardware Envelopes

### G2 Rev B (Primary)
- **FPGA**: Xilinx Spartan-6 `XC6SLX150-2FGG484`
- **CPU Core**: Hazard3 RV32 (`50 MHz` system clock)
- **DRAM**: `128 MB` Dual-Bank DDR2 (`64 MB` Bank A + `64 MB` Bank B lockstep, `100 MHz` CK / `200 MT/s`, `800 MB/s` peak, synchronous 2:1 `50 MHz` SoC bus)
- **Flash**: `16 MB` SPI Flash (MultiBoot-safe partitioning; `6.25 MB` user SPIFS region for boot configuration, kernel ELF, and initial ramdisk only)
- **On-Chip Cache / SRAM**: `16 KB` PIPT I-Cache, `8 KB` PIPT Write-Through D-Cache, `16 KB` Boot SRAM ROM, `16 KB` Zero-Wait Scratchpad SRAM
- **Peripherals**: Debug UART (`115200 8N1`), Timer/IRQ controller, GPIO + RGB PWM LED, Dual Chrontel `CH7301C` DVI/VGA Scanout + 2D Blitter + `64x64` HW Cursor, SMSC `USB3300` ULPI USB 2.0 Host (`USB2514` 4-port hub), Marvell `88E1119R` `10/100/1000 Mbps` GMII/MII Ethernet MAC, Wolfson `WM8750` audio codec, `secworks` AES/ChaCha20 crypto accelerator

### G1 (Supported)
- **FPGA**: Xilinx Spartan-3E `XC3S1600E-5FGG320C`
- **CPU Core**: Hazard3 RV32 (`25 MHz` system clock)
- **DRAM**: `32 MB` Mobile LPDDR (`MT46H8M32LFB5-6`, `50 MHz` DDR / `25 MHz` SoC bus)
- **Flash**: `1 MB` Micron `M25P80` (also verified on `4 MB` Macronix `MX25L3233F`, `64 KB` sectors)
- **Peripherals**: Debug UART (`115200 8N1`), Timer/IRQ controller, GPIO + RGB LED, Single-Head VGA (`THS8135` DAC + `ICS307M` clock synth, `640x480x8` EDID), NXP `ISP1760BE` USB 2.0 Host (`USB2513` hub, HID + MSC `sd0`), Micrel `KSZ8721BL` `10/100 Mbps` MII Ethernet PHY
- **Omitted to fit `XC3S1600E`**: Audio (`ENABLE_AUDIO=0`), hardware crypto (`ENABLE_CRYPTO=0`), dual-head video (`DUAL_HEAD=0`), and L2 cache (`ENABLE_L2=0`)

### G2 Rev C (Partial / Planned)
- **FPGA**: Xilinx Spartan-6 `XC6SLX100-2FGG484`
- **Target Envelope**: `50 MHz` SoC, `128 MB` DDR2, `8 MB` SPI Flash (`64 KB` sectors)
- **Current Support**: `SYS_ID_G2C` / `BOARD_IS_G2C()`, `8 MB` MultiBoot flash slot definitions, and `panoflash.py`/`panotool.py` recognition; dedicated `Makefile.pano` build target, UCF floorplan, `8 MB` SPIFS sizing, timing closure, and hardware bringup are not yet implemented.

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
