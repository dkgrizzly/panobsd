# SPEC-002: G2 Rev B Physical & Virtual Memory Map

## 1. Physical Memory Map (G2 Rev B SoC)
| Physical Range | Size | Target | Notes |
| :--- | :--- | :--- | :--- |
| `0x0000_0000 – 0x0000_3FFF` | `16 KB` | Boot SRAM ROM | Dual-port BRAM pre-initialized with `boot.hex` |
| `0x1000_0000 – 0x1000_0FFF` | `4 KB` | System / Timer / IRQ | `SYS_ID`, `MTIMECMP`, `IRQ_PENDING/ENABLE`, `SOFT_RESET` |
| `0x1000_1000 – 0x1000_1FFF` | `4 KB` | GPIO & Debug UART | `115200 8N1` TX/RX FIFO, button, RGB PWM LEDs, resets |
| `0x1000_2000 – 0x1000_2FFF` | `4 KB` | SPI Flash Master | `16 MB` SPI flash (MultiBoot-safe regions) |
| `0x1000_3000 – 0x1000_3FFF` | `4 KB` | Audio Clock & I2C Master | Shared I2C bus (`WM8750` / `CH7301C` / EDID) and G2 audio DCM control |
| `0x1000_4000 – 0x1000_4FFF` | `4 KB` | Audio I2S DMA Engine | `WM8750` stereo 16/24-bit I2S TX/RX + DDR2 DMA ring (`ARB_AUD` priority: `VID0 > VID1 > AUD > BLIT > DC > IC`) |
| `0x1000_5000 – 0x1000_5FFF` | `4 KB` | Ethernet MAC + MDIO | `10/100/1000 Mbps` GMII/MII MAC (`Marvell 88E1119R`) |
| `0x1000_6000 – 0x1000_7FFF` | `8 KB` | Display, 2D Blitter & HW Cursor | Dual `CH7301C` scanout (`DVI0`/`DVI1`), `FillRect`/`CopyRect` (`BLIT_FMT_PAL8` bit 3), `VID_CTRL_FMT_PAL8` (bit 9), `VID_CTRL_MIRROR_H0` (Head 1 bit 8, zero Head 1 DMA), 256×24-bit FB CLUT at `+0x800..+0xBFC` (`0x00RRGGBB`), `64x64` ARGB cursor |
| `0x1000_8000 – 0x1000_8FFF` | `4 KB` | Crypto Accelerator | `crypto0` (`/dev/crypto`, major `23`, `PTCR` `0x50544352`): AES-128/256, AES-GCM, GHASH, ChaCha20, RNG for Mbed TLS offload |
| `0x2000_0000 – 0x2007_FFFF` | `512 KB` | ULPI USB Host | `SMSC USB3300` ULPI + `USB2514` hub (`480 Mbps` HS + FS/LS, 512 B BRAM TX/RX at `0x400`/`0x800`, HW chirp, `PING`/`NYET`, `SSPLIT`/`CSPLIT`) |
| `0x3000_0000 – 0x3000_3FFF` | `16 KB` | Scratchpad SRAM | Zero-wait kernel fast stack / hot buffers |
| `0x4000_0000 – 0x47FF_FFFF` | `128 MB` | DDR2 (Cached) | Dual-Bank A+B DDR2 via `I$` and `D$` |
| `0x6000_0000 – 0x67FF_FFFF` | `128 MB` | DDR2 (Uncached Alias) | Bypasses D-cache (DMA buffers, framebuffer scanout) |

## 2. PanoBSD Kernel Physical DDR2 Layout (Initial M1–M4 Envelope)
- `0x4000_0000 – 0x403F_FFFF` (`4 MB`): Reserved / Kernel text+data+bss (`KSEG0` `0x8000_0000..`) & Stage-2 `panoboot` handoff area
- `0x4040_0000 – 0x46FF_FFFF` (`108 MB`): Managed physical page pool (`pmap` free pages, kernel heap, buffer cache, optional `md0` ramdisk)
- `0x4700_0000 – 0x47FF_FFFF` (`16 MB`): Uncached DMA & framebuffer pool (`0x6700_0000` / `KSEG1` `0xA700_0000`: display scanout framebuffers, Ethernet TX/RX rings, USB bounce buffers)

## 3. Interrupt Assignments
- Timer IRQ (`timer_irq`): `MTIME >= MTIMECMP` (`SYS_BASE + 0x10..0x1C`, 1 MHz microsecond tick -> BSD `hz = 100` or `250`)
- External IRQs (`irq[15:0]`):
  - Bit `0`: GPIO Front Button (`gpio_btn_irq`)
  - Bit `1`: Audio I2S DMA Half/Wrap/Underrun (`aud_irq`)
  - Bit `2`: Display VBlank / Blitter Done (`vga_irq`)
  - Bit `3`: ULPI USB Host (`usb_irq`)
  - Bit `4`: Ethernet MAC RX/TX (`eth_irq`)
  - Bit `5`: Debug UART RX Ready (added cleanly in M3 when needed for interrupt-driven serial console)
