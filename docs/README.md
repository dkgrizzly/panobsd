# PanoBSD Documentation Index

## Roadmaps & Upstream Base

- [milestones.md](milestones.md) — Ordered **M0–M11** development roadmap, target hardware status (**G2 Rev B**, **G1**, **G2 Rev C**), and exit verification gates
- [README.LiteBSD.md](README.LiteBSD.md) — Original upstream LiteBSD (`PIC32MZ`) overview preserved for reference

## Technical Specifications

- [specs/SPEC-000-architecture.md](specs/SPEC-000-architecture.md) — System architecture, target hardware envelopes (**G2 Rev B**, **G1**, **G2 Rev C**), RV32IMAC+B ABI, and repository hygiene rules
- [specs/SPEC-001-hazard3-tlb-mmu.md](specs/SPEC-001-hazard3-tlb-mmu.md) — MIPS-style 32-entry software-managed TLB, VA segments (`USEG`/`KSEG0`/`KSEG1`/`KSEG2`), and CSRs (`0x7C0`–`0x7C7`)
- [specs/SPEC-002-g2b-soc-memory-map.md](specs/SPEC-002-g2b-soc-memory-map.md) — G2 Rev B physical/virtual address map, 128 MB DDR2, PIPT caches, MMIO, and IRQs
- [specs/SPEC-003-boot-storage.md](specs/SPEC-003-boot-storage.md) — Two-stage boot (`boot_rom` + `panoboot`/`panoboot-g1`), flash layouts (**G2 Rev B**, **G1**, **G2 Rev C**), SPIFS boot-only policy, TFTP, `md0`, NFS root, and USB `sd0`
- [specs/SPEC-004-console-fb-hid-x11.md](specs/SPEC-004-console-fb-hid-x11.md) — `uart0`, disconnectable VT100 framebuffer console (`/dev/fb0`), ULPI HID (`ukbd0`/`ums0`), `telnetd`, and X11 path
