# SPEC-004: Consoles, Framebuffer, USB HID Input & X11 Target

## 1. Multi-Console Model
PanoBSD supports three concurrent console paths cleanly:
1. **`uart0` (`tty00`)**: Always available in Verilator and on the physical `115200 8N1` debug UART header; usable as primary or mirror serial console (`boothowto` selectable).
2. **DVI/VGA Framebuffer VT100 Console (`/dev/ttyv0` on `/dev/fb0`)**:
   - Driven by the G2 Display Controller (`video_ctrl.v`, default EDID-selected `RGB565` mode up to `1920x1080`, or `XRGB8888` up to `1280x720`).
   - Uses an `8x16` crisp bitmap font and **disconnectable VT100 terminal emulator** over `blitter_2d.v`:
     - Character cell backgrounds/clears and full-screen scrolling use hardware `FillRect` and overlap-safe `CopyRect` in uncached DDR2 (`0x6700_0000`).
     - Supports `ioctl` / `KDSETMODE` (`KD_TEXT` vs `KD_GRAPHICS`) so userland X11 (`Xfbdev`) can cleanly disconnect the kernel VT100 renderer from `/dev/fb0` and restore it on X server exit or VT switch.
3. **Network Login (`telnetd`)**: Once `if_pano` Ethernet and BSD TCP/IPv4 are up (M5), standard `/usr/libexec/telnetd` provides remote terminal sessions.

## 2. `/dev/fb0` Kernel Interface (Designed for X11)
- Physical uncached framebuffer (`0x6700_0000`) mmap'able into U-mode `USEG` with `MTLB_ENTRYLO.C = 0, U = 1, R = 1, W = 1`.
- `FBIOGET_INFO` / `FBIOSET_MODE` ioctls returning/setting active resolution, pitch, depth (`16` or `32`), EDID modes, and blitter/cursor capabilities.
- Accelerated 2D ioctls (`FBIO_BLIT_FILL`, `FBIO_BLIT_COPY`, `FBIO_CURSOR_SET`, `FBIO_CURSOR_MOVE`) exposing hardware acceleration safely to userland without giving U-mode raw MMIO register access.

## 3. USB HID Keyboard & Mouse (`ukbd0`, `ums0`)
- Kernel ULPI USB host driver (`usb_ulpi`) enumerates the onboard `SMSC USB2514` hub and composite multi-interface HID devices (M4):
  - **Keyboard (`ukbd0` -> VT100 / `/dev/wskbd` or raw scan/key events)**: Feeds the active VT100 console tty or detaches to raw key events for X11.
  - **Mouse (`ums0` -> `/dev/ums0`)**: Decodes boot + full HID relative mouse (`dx`, `dy`, buttons, vertical/horizontal wheel), updates hardware cursor position when active in GUI/X11, and delivers standard 3-byte/5-byte mouse packets (`IMPS/2` or BSD `mouse` protocol) to X11.

## 4. Long-Term X11 Path (M8)
With U-mode VM + `mmap(/dev/fb0)` + uncached PTEs + `ukbd0`/`ums0` + BSD Unix domain sockets, a static **KDrive / Xfbdev** server can run directly in U-mode without modifying the kernel display architecture established in M4.
