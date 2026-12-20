#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate kernel build defines, headers, and optional source lists from a 4.4BSD kernel config."""

import os
import sys


FS_OPTION_SRCS = {
    "KERNFS": [
        "sys/miscfs/kernfs/kernfs_vfsops.c",
        "sys/miscfs/kernfs/kernfs_vnops.c",
    ],
    "FDESC": [
        "sys/miscfs/fdesc/fdesc_vfsops.c",
        "sys/miscfs/fdesc/fdesc_vnops.c",
    ],
    "PROCFS": [
        "sys/miscfs/procfs/procfs_subr.c",
        "sys/miscfs/procfs/procfs_vnops.c",
        "sys/miscfs/procfs/procfs_vfsops.c",
        "sys/miscfs/procfs/procfs_note.c",
        "sys/miscfs/procfs/procfs_mem.c",
        "sys/miscfs/procfs/procfs_ctl.c",
        "sys/miscfs/procfs/procfs_status.c",
        "sys/miscfs/procfs/procfs_regs.c",
        "sys/miscfs/procfs/procfs_fpregs.c",
        "sys/riscv/riscv/procfs_machdep.c",
    ],
}


def write_if_changed(path: str, content: str) -> bool:
    """Write content to path only when the existing file differs."""
    if os.path.isfile(path):
        with open(path, "r", encoding="utf-8") as fh:
            if fh.read() == content:
                return False
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(content)
    return True


def parse_config(config_path: str) -> tuple[list[str], set[str], int | None]:
    """Parse 4.4BSD machine config directives into compiler defines, option keys, and NPTY."""
    defines: list[str] = []
    enabled_opts: set[str] = set()
    npty: int | None = None

    with open(config_path, "r", encoding="utf-8") as fh:
        for raw_line in fh:
            line = raw_line.split("#", 1)[0].strip()
            if not line:
                continue

            parts = line.split(None, 1)
            kw = parts[0].lower()
            rest = parts[1].strip() if len(parts) > 1 else ""

            if kw == "ident" and rest:
                ident = rest.split()[0].strip('"').upper()
                defines.append(f"-D{ident}")
            elif kw == "timezone" and rest:
                tz_toks = rest.split()
                hours = float(tz_toks[0])
                minutes = int(round(hours * 60.0))
                dst_val = 0
                if len(tz_toks) >= 2 and tz_toks[1].lower() == "dst":
                    dst_val = int(tz_toks[2]) if len(tz_toks) >= 3 else 1
                defines.append(f"-DTIMEZONE={minutes}")
                defines.append(f"-DDST={dst_val}")
            elif kw == "maxusers" and rest:
                defines.append(f"-DMAXUSERS={int(rest.split()[0])}")
            elif kw == "options" and rest:
                for raw_opt in rest.split(","):
                    opt = raw_opt.strip().strip('"').strip()
                    if not opt:
                        continue
                    defines.append(f"-D{opt}")
                    enabled_opts.add(opt.split("=", 1)[0].strip().upper())
            elif kw == "pseudo-device" and rest:
                pd_toks = rest.split()
                if pd_toks[0].lower() == "pty":
                    npty = int(pd_toks[1]) if len(pd_toks) >= 2 else 1

    return defines, enabled_opts, npty


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: kconfig.py <config_file> <kbuild_dir>", file=sys.stderr)
        return 2

    config_path = sys.argv[1]
    kbuild_dir = sys.argv[2]
    os.makedirs(kbuild_dir, exist_ok=True)

    defines, enabled_opts, npty = parse_config(config_path)

    opt_srcs: list[str] = []
    for opt_name, srcs in FS_OPTION_SRCS.items():
        if opt_name in enabled_opts:
            opt_srcs.extend(srcs)

    kconf_lines = [
        f"# Auto-generated from {config_path} by tools/kconfig.py",
        f"KCONF_DEFS := {' '.join(defines)}",
        f"KCONF_SRCS := {' '.join(opt_srcs)}",
        "",
    ]
    changed = write_if_changed(os.path.join(kbuild_dir, "kconf.mk"), "\n".join(kconf_lines))

    if npty is not None:
        changed |= write_if_changed(os.path.join(kbuild_dir, "pty.h"), f"#define NPTY {npty}\n")

    stamp_path = os.path.join(kbuild_dir, "kconf.stamp")
    if changed or not os.path.isfile(stamp_path):
        with open(stamp_path, "w", encoding="utf-8") as fh:
            fh.write("configured\n")

    return 0


if __name__ == "__main__":
    sys.exit(main())
