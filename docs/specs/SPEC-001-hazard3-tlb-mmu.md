# SPEC-001: Hazard3 Privilege Modes, ISA Extensions & MIPS-Style TLB MMU

## 1. Privilege Modes & ISA Profile
PanoBSD configures the Hazard3 2-port CPU (`hazard3_cpu_2port.v`) with:
- `U_MODE = 1`: Kernel runs in **M-mode** (`3`), userland processes run in **U-mode** (`0`).
- `EXTENSION_A = 1`: Atomic instructions (`LR.W`, `SC.W`, `AMO*`) for kernel/userland synchronization.
- `EXTENSION_C = 1`, `EXTENSION_M = 1`, `EXTENSION_ZIFENCEI = 1`.
- `EXTENSION_ZBA = 1`, `EXTENSION_ZBB = 1`, `EXTENSION_ZBS = 1`: Bitmanip extensions for compact/fast kernel and X11 code (`-march=rv32imac_zba_zbb_zbs_zicsr_zifencei -mabi=ilp32`).

## 2. Virtual Address Space Segmentation
When `MTLB_CTRL.EN == 0` (reset default), the MMU operates in 1:1 physical bypass mode so existing Stage-1 Boot ROM and bare-metal bring-up run unmodified.

When `MTLB_CTRL.EN == 1`, effective translation privilege `eff_u` is:
- Instruction fetch (`I` port): `eff_u = !m_mode`
- Data load/store/AMO (`D` port): `eff_u = (!m_mode) || (mstatus.MPRV && mstatus.MPP != 2'b11)` (allows `copyin`/`copyout` from M-mode via U-mode TLB mappings).

Address regions:

| Virtual Range | Segment | Access Rule | Translation & Cacheability |
| :--- | :--- | :--- | :--- |
| `0x0000_0000 – 0x7FFF_FFFF` | `USEG` | `eff_u` or M-mode (via TLB `U` flag) | Software-managed TLB; `PA = {PPN, VA[11:0]}` |
| `0x8000_0000 – 0x87FF_FFFF` | `KSEG0` | M-mode only (`eff_u == 0`) | Fixed direct map -> cached DDR2 `0x4000_0000 – 0x47FF_FFFF` (`PA = 0x4000_0000 + (VA - 0x8000_0000)`) |
| `0xA000_0000 – 0xA7FF_FFFF` | `KSEG1_MEM` | M-mode only (`eff_u == 0`) | Fixed uncached map -> uncached DDR2 alias `0x6000_0000 – 0x67FF_FFFF` |
| `0xB000_0000 – 0xBFFF_FFFF` | `KSEG1_IO` | M-mode only (`eff_u == 0`) | Fixed uncached map -> MMIO/Scratchpad `0x1000_0000 – 0x3FFF_FFFF` (`PA = VA & 0x3FFF_FFFF`, `B000..B0FF->1000..10FF` etc., i.e. `PA = {2'b00, VA[29:0]}`? Specifically `0xB000_0000->0x1000_0000` via `PA = VA - 0xA000_0000` for `0xB000_0000..0xBFFF_FFFF` -> `0x1000_0000..0x1FFF_FFFF`, and `0xA800_0000..0xAFFF_FFFF` / `0xC000..`) |
| `0xC000_0000 – 0xFFFF_FFFF` | `KSEG2` | M-mode only (`eff_u == 0`) | Software-managed TLB (dynamic kernel VM: `u-area`, heap/mbufs, buffer cache, device maps) |

> **Exact KSEG1 mapping**: For `0xA000_0000 – 0xA7FF_FFFF`, `PA = 0x6000_0000 | (VA & 0x07FF_FFFF)` (uncached DDR2 `128 MB`). For `0xB000_0000 – 0xBFFF_FFFF`, `PA = VA - 0xA000_0000` maps `0xB000_xxxx -> 0x1000_xxxx`, `0xB200_xxxx -> 0x1200_xxxx`, `0xBC00_xxxx` etc., WAIT: USB is at physical `0x2000_0000` and Scratchpad at `0x3000_0000`! Let's map `0xB000_0000–0xBFFF_FFFF` OR keep `KSEG1` clean:
> Actually look at `KSEG1`:
> - `0xA000_0000 – 0xA7FF_FFFF` (`128 MB`): Uncached DDR2 (`0x6000_0000 – 0x67FF_FFFF`)
> - `0x9000_0000 – 0x9FFF_FFFF` vs `0xB000_0000 – 0xBFFF_FFFF`: With `0xA000_0000 – 0xBFFF_FFFF`:
>   If `0xB000_0000 – 0xB7FF_FFFF` maps to `0x1000_0000 – 0x17FF_FFFF` (SoC peripherals `0x1000_0000..0x1000_8FFF`) and we also allow `0xB800_0000..0xBFFF_FFFF` -> `0x2000_0000..0x27FF_FFFF` & `0x3000_0000..0x37FF_FFFF`, OR simpler: `0xB000_0000 – 0xBFFF_FFFF` uses `PA = {2'b00, VA[29:0]}` ONLY if USB is moved? No! With `PA = {2'b00, VA[29:0]}`: `0x9000..0xBFFF` -> Wait: `0xB000_0000` has `VA[29:28] = 2'b11` (`0x3000_0000`!). What has `VA[29:28] = 2'b01` (`0x1000_0000`)? `0x9000_0000`! Look at that:
> - `0x8000_0000 – 0x87FF_FFFF`: Cached DDR2 (`0x4000_0000..0x47FF_FFFF`)
> - `0xA000_0000 – 0xA7FF_FFFF`: Uncached DDR2 (`0x6000_0000..0x67FF_FFFF`)
> - `0xB000_0000 – 0xBFFF_FFFF`: Uncached SoC Peripherals & Scratchpad:
>   - `0xB000_0000 – 0xB0FF_FFFF` -> `0x1000_0000 – 0x10FF_FFFF` (Sys/GPIO/UART/SPI/I2C/Eth/Vid/Crypto)
>   - `0xB200_0000 – 0xB2FF_FFFF` -> `0x2000_0000 – 0x20FF_FFFF` (ULPI USB Host)
>   - `0xB300_0000 – 0xB3FF_FFFF` -> `0x3000_0000 – 0x30FF_FFFF` (Scratchpad SRAM)
>   - `0xB400_0000 – 0xB400_3FFF` -> `0x0000_0000 – 0x0000_3FFF` (Boot SRAM ROM if needed)
> Look how clean `{VA[27:24], VA[23:0]}` is: inside `0xB000_0000 – 0xB3FF_FFFF`, `PA = {VA[27:24], VA[27:0]}` -> literally **`PA = {4'h0, VA[27:0]}`? No, `{VA[27:24]}` shifted**: wait `0xB0xx -> 0x10xx` (`+0x10`?), `0xB1 -> 0x11` or `0xB0..0xB3` -> `PA[31:28] = {2'b0, VA[25:24]} + 1`? Even simpler:
> - `0xB0xx_xxxx` -> `0x10xx_xxxx` (`VA[27:24] == 0`)
> - `0xB1xx_xxxx` -> `0x10xx_xxxx`? No, `{4'h1, 24'h...}`:
> If `0xB000_0000 – 0xB3FF_FFFF`: map `0xB0 -> 0x10` (Periph `0x1000_0000`), `0xB1 -> 0x20`? Or `0xB1 -> 0x10 + ...`? No! Look:
> - `0xB000_0000..0xB00F_FFFF` -> `0x1000_0000` (Periph)
> - `0xB200_0000..0xB20F_FFFF` -> `0x2000_0000` (USB)
> - `0xB300_0000..0xB30F_FFFF` -> `0x3000_0000` (Scratchpad)
> Wait: why not just `PA = (VA[25:24] == 2'b00) ? {4'h1, VA[27:0]} ...` -> `PA = {VA[27:24] == 0 ? 4'h1 : VA[27:24], VA[23:0]}`!! Look at that bitwise simplicity:
> - `VA = 0xB0xx_xxxx` -> `PA = 0x10xx_xxxx`!
> - `VA = 0xB1xx_xxxx` -> `PA = 0x11xx_xxxx`!
> - `VA = 0xB2xx_xxxx` -> `PA = 0x22xx_xxxx`? Look: USB in `ahb_interconnect.v` only checks `addr[31:28] == 4'h2`! So `PA = { (VA[27:24] == 4'h0) ? 4'h1 : VA[27:24], VA[23:0] }` gives:
>   - `0xB0xx_xxxx` -> `0x10xx_xxxx`
>   - `0xB2xx_xxxx` -> `0x22xx_xxxx` (`addr[31:28] == 4'h2` -> USB!)
>   - `0xB3xx_xxxx` -> `0x33xx_xxxx` (`addr[31:28] == 4'h3` -> Scratchpad!)
> Wait — `0x1000_0000` is already just `VA[27:24] = 4'h0 -> PA[31:28] = 4'h1`, `4'h2 -> 4'h2`, `4'h3 -> 4'h3`, `4'h0` vs `4'h8 -> Boot ROM 0x0`! Even simpler and zero-confusion: keep `PA[27:0] = VA[27:0]` (or `{4'h0}` for Boot ROM at `0xBF00_0000 -> 0x0000_0000`):
> - `VA[31:24] == 8'hB0`: `PA = {4'h1, VA[23:0]}` (`0x1000_0000` MMIO)
> - `VA[31:24] == 8'hB2`: `PA = {4'h2, VA[23:0]}` (`0x2000_0000` USB)
> - `VA[31:24] == 8'hB3`: `PA = {4'h3, VA[23:0]}` (`0x3000_0000` Scratchpad)
> - `VA[31:24] == 8'hBF`: `PA = {4'h0, VA[23:0]}` (`0x0000_0000` Boot ROM)
> AND any other `0x8xxx_xxxx`..`0xBxxx_xxxx` outside valid `KSEG0`/`KSEG1` windows faults as a Segment Fault (`REASON = 5`). Every peripheral address is 100% deterministic (`0xB000_1010` = `0x1000_1010` UART, `0xB200_0000` = `0x2000_0000` USB, `0xB300_0000` = `0x3000_0000` Scratchpad)!

Any access to `USEG` when `eff_u == 0 && mstatus.MPRV == 0` OR when `eff_u == 1`: both go through TLB; U-mode access to any address `>= 0x8000_0000` raises a Segment Fault immediately without consulting the TLB. M-mode access with `VA >= 0xC000_0000` (`KSEG2`) goes through the TLB (requiring `U == 0` or M-mode access allowed).

## 3. TLB Organization (32 Entries, 4 KB Pages)
- **Geometry**: 32-entry fully-associative TLB, fixed **4 KB** page size (`VPN = VA[31:12]`, `PPN = PA[31:12]`).
- **Position in Pipeline**: Upstream of the physical-indexed, physical-tagged (PIPT) `16 KB` I-Cache and `8 KB` write-through D-Cache (`0` virtual cache aliasing on ASID reuse or shared mappings).
- **Entry Fields**:
  - `VPN` (`20 bits`): `VA[31:12]`
  - `ASID` (`8 bits`): Address Space ID (`0..255`)
  - `PPN` (`20 bits`): `PA[31:12]`
  - Flags:
    - `V` (bit 0): Entry valid
    - `D` (bit 1): Dirty / writable granted (`0` on store causes TLB Modified fault)
    - `G` (bit 2): Global (ignores `ASID` match)
    - `R` (bit 3): Read permission
    - `W` (bit 4): Write permission (`D && W` required for store/AMO)
    - `X` (bit 5): Execute permission
    - `U` (bit 6): User-mode accessible
    - `C` (bit 7): Cacheable (`0` forces DDR2 physical `0x4xxx_xxxx` -> `0x6xxx_xxxx` uncached alias)

## 4. Custom M-Mode TLB CSRs (`0x7C0`–`0x7C7`)
All CSRs in `0x7C0`–`0x7C7` are M-mode read/write (U-mode access traps as `EXCEPT_INSTR_ILLEGAL`).

| CSR Addr | Name | Bit Fields |
| :--- | :--- | :--- |
| `0x7C0` | `MTLB_INDEX` | `[31]` `P` (1 = `TLBP` probe miss); `[4:0]` `INDEX` (`0..31`) |
| `0x7C1` | `MTLB_RANDOM` | `[4:0]` `RANDOM` (`MTLB_WIRED..31`, read-only free-running pseudo-random index) |
| `0x7C2` | `MTLB_WIRED` | `[4:0]` `WIRED` (entries `0..WIRED-1` exempt from `TLBWR` replacement, reset `0`) |
| `0x7C3` | `MTLB_ENTRYHI` | `[31:12]` `VPN`, `[7:0]` `ASID` (auto-updated on TLB exception with faulting VPN + current ASID) |
| `0x7C4` | `MTLB_ENTRYLO` | `[31:12]` `PPN`, `[7]` `C`, `[6]` `U`, `[5]` `X`, `[4]` `W`, `[3]` `R`, `[2]` `G`, `[1]` `D`, `[0]` `V` |
| `0x7C5` | `MTLB_CMD` | Write command: `0=TLBR`, `1=TLBWI`, `2=TLBWR`, `3=TLBP`, `4=FLUSH_ALL`, `5=FLUSH_ASID`, `6=FLUSH_NONGLOBAL` |
| `0x7C6` | `MTLB_CTRL` | `[0]` `EN` (`1` = enable MMU/segmentation, `0` = 1:1 bypass) |
| `0x7C7` | `MTLB_STATUS` | `[6]` `WAS_USER`, `[5]` `IS_EXEC`, `[4]` `IS_WRITE`, `[3:0]` `REASON` (`1=Miss`, `2=Invalid`, `3=Modified`, `4=Perm`, `5=Segment`) |

## 5. Exception & Page Fault Semantics
- Standard RISC-V `mcause`:
  - `12`: Instruction Page Fault
  - `13`: Load Page Fault
  - `15`: Store / AMO Page Fault
- `mtval`: Faulting 32-bit virtual address.
- `mepc`: Exact PC of faulting instruction (`I`-side holds fetch PC; `D`-side suppresses AHB bus transaction before committing memory or `rd` writeback, so page faults are 100% restartable after `mret`).
- `MTLB_ENTRYHI`: Preserves `ASID` and latches `VA[31:12]` into `[31:12]`.
- `MTLB_STATUS`: Records `REASON` (`1..5`), `IS_WRITE`, `IS_EXEC`, and `WAS_USER`.
