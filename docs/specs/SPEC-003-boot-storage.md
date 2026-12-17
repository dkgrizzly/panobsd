# SPEC-003: Two-Stage Boot & Storage Architecture

## 1. SPI Flash Policy & Partitioning (G2 Rev B, `16 MB`)
SPI flash is **not** used as a general-purpose runtime root filesystem. On G2 Rev B (`M25P128`-compatible `16 MB`, `256 KB` sectors):
- `0x000000 – 0x8BFFFF`: FPGA Golden + MultiBoot application bitstream slots (`0x480000 – 0x8BFFFF` application gateware)
- `0x8C0000 – 0x8FFFFF`: Factory MAC sector (`0x8C000D` 3-byte OUI suffix, protected)
- `0x900000 – 0x93FFFF` (`256 KB`): Stage-2 `panoboot` application image (`PTFW` header + LZ4-compressed binary), loaded at `0x4000_0000` by Stage-1 Boot ROM and self-relocated to `0x46E0_0000`
- `0x940000 – 0x97FFFF` (`256 KB`): Persistent `PTCF` hardware/network config sector
- `0x980000 – 0xFBFFFF` (`6.25 MB`, `1600 x 4 KB` LittleFS blocks): Boot volume (`/boot/`) holding **only**:
  - Persistent bootloader configuration (`/boot/boot.cfg`: timeout, autoboot, `boot_source`, `kernel`, `ramdisk`, `bootargs`, `net_mode`, static/TFTP network fields)
  - Kernel ELF32 image(s) (`/boot/vmunix`)
  - Initial memory disk image (`/boot/ramdisk.fs`)
- `0xFC0000 – 0xFFFFFF` (`256 KB`): Preserved `G2_LDR_SETTINGS` sector

## 2. Two-Stage Boot Flow
1. **Stage 1 (`boot/rom/`, `8 KB` BRAM)**:
   - Calibrates G2 dual-bank DDR2 read DQS tap (`0x1000_0028`).
   - Checks `panoflash.py` Ethernet recovery (`UDP/5054` magic).
   - Reads `PTFW` header at `0x900000`, validates CRC-32, LZ4-decompresses `panoboot` into DDR2 (`0x4000_0000`), and jumps with MMU disabled (`MTLB_CTRL.EN = 0`).
2. **Stage 2 (`boot/panoboot/`, M2)**:
   - Self-relocates to `0x46E0_0000` (with 256 KB SPIFS sector RMW cache at `0x46D0_0000` and stack top at `0x46DFFFE0`), brings up DVI0 `640x480@60` blitter text console (`0x4700_0000`), reads EDID, mounts LittleFS SPIFS (`/boot/`), and parses `/boot/boot.cfg`.
   - Initializes Gigabit Ethernet (`88E1119R` + `eth_mac`), DHCP/static IPv4, RFC 1350 TFTP client, UDP `:5054` `panoflash`/`panotool` maintenance server (`DISCOVER`, `CONSOLE`, `VFS_*`, protected `FLASH_*`), and interactive UART/UDP CLI (`help`, `info`, `ls`, `cat`, `rm`, `format`, `set`, `save`, `net`, `tftp`, `boot`, `reboot`).
   - Loads `PT_LOAD` segments of an `EM_RISCV` ELF32 kernel (translating `KSEG0`/`KSEG1` to physical DDR2 `0x4000_0000..0x40FF_FFFF`), loads optional `md0` ramdisk at `0x4100_0000`, writes `panobsd_bootinfo_t` (with CRC-32) to `0x46FF_0000`, flushes I$/D$, and jumps to `entry_phys` with `a0 = 0x46FF_0000`, `a1 = 0x50425344` (`"PBSD"`), and `MTLB_CTRL.EN = 0`.

## 3. Root Filesystem Progression
- **M3 (`md0`)**: In-memory FFS ramdisk in DDR2 loaded by `panoboot` (or embedded for Verilator).
- **M5 (`nfs`)**: Diskless BSD **NFSv2/v3** root filesystem over Gigabit Ethernet (`if_pano`).
- **M6 (`sd0`)**: USB Mass Storage (`sd0`) `3700 MiB` 4-partition MBR layout via ULPI USB 2.0 host (`sd0a` `256 MiB` `/` FFS, `sd0b` `128 MiB` swap, `sd0c` `1536 MiB` `/home` FFS, `sd0d` `1779 MiB` `/usr` FFS).
- **Init & Service Ordering (`rc.d`)**: NetBSD post-1.5 startup/shutdown framework using `/sbin/rcorder`, `/etc/rc.subr`, `/etc/rc`, `/etc/rc.shutdown`, `/etc/defaults/rc.conf`, `/etc/rc.conf`, and `/etc/rc.d/*.sh` (invoked in-process with `.sh` suffixes, and hooked into `shutdown`/`reboot`/`halt`).
