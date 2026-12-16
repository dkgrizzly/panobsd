#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a bootable MBR + 4.4BSD FFS (+ optional swap) USB disk image for PanoBSD."""

import argparse
import os
import shutil
import struct
import subprocess
import tempfile

SECTOR_SIZE = 512
PTYPE_BSDFFS = 0xB7
PTYPE_SWAP = 0xB8


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Build MBR-partitioned USB root disk image with 4.4BSD FFS rootfs."
    )
    ap.add_argument("--ufstool", required=True, help="Path to host build/ufstool")
    ap.add_argument("--manifest", required=True, help="Path to ufstool manifest")
    ap.add_argument("--rootfs", required=True, help="Path to populated rootfs directory")
    ap.add_argument("--output", default="build/panobsd_usb.img", help="Output disk image path")
    ap.add_argument("--root-mb", type=int, default=24, help="Root FFS partition size in MiB")
    ap.add_argument("--swap-mb", type=int, default=8, help="Swap partition size in MiB (0=none)")
    ap.add_argument(
        "--align-sectors", type=int, default=2048, help="Starting LBA for slice a (512B sectors)"
    )
    args = ap.parse_args()

    if args.root_mb < 4:
        raise SystemExit("--root-mb must be >= 4")
    if args.swap_mb < 0:
        raise SystemExit("--swap-mb must be >= 0")
    if args.align_sectors < 1:
        raise SystemExit("--align-sectors must be >= 1")

    root_kb = args.root_mb * 1024
    root_secs = args.root_mb * 2048
    swap_secs = args.swap_mb * 2048
    total_secs = args.align_sectors + root_secs + swap_secs
    total_bytes = total_secs * SECTOR_SIZE

    out_dir = os.path.dirname(os.path.abspath(args.output))
    os.makedirs(out_dir, exist_ok=True)

    fd, tmp_ffs = tempfile.mkstemp(prefix="panobsd_usb_ffs_", suffix=".img", dir=out_dir)
    os.close(fd)
    try:
        os.unlink(tmp_ffs)
        subprocess.run(
            [
                args.ufstool,
                "--new",
                f"--size={root_kb}",
                f"--manifest={args.manifest}",
                tmp_ffs,
                args.rootfs,
            ],
            check=True,
        )
        subprocess.run([args.ufstool, "--check", tmp_ffs], check=True)

        ffs_size = os.path.getsize(tmp_ffs)
        if ffs_size > root_secs * SECTOR_SIZE:
            raise SystemExit(
                f"Generated FFS ({ffs_size} bytes) exceeds partition size ({root_secs * SECTOR_SIZE})"
            )

        mbr = bytearray(SECTOR_SIZE)
        # Partition 0 (sd0a): active 4.4BSD FFS root
        struct.pack_into(
            "<BBBBBBBBII",
            mbr,
            446,
            0x80,
            0,
            0,
            0,
            PTYPE_BSDFFS,
            0,
            0,
            0,
            args.align_sectors,
            root_secs,
        )
        # Partition 1 (sd0b): optional swap
        if swap_secs > 0:
            struct.pack_into(
                "<BBBBBBBBII",
                mbr,
                446 + 16,
                0x00,
                0,
                0,
                0,
                PTYPE_SWAP,
                0,
                0,
                0,
                args.align_sectors + root_secs,
                swap_secs,
            )
        mbr[510] = 0x55
        mbr[511] = 0xAA

        with open(args.output, "wb") as out_f:
            out_f.write(mbr)
            out_f.seek(args.align_sectors * SECTOR_SIZE)
            with open(tmp_ffs, "rb") as ffs_f:
                shutil.copyfileobj(ffs_f, out_f, length=1024 * 1024)
            out_f.truncate(total_bytes)

        print(
            f"USB root image {args.output}: {total_bytes // (1024 * 1024)} MiB "
            f"({total_secs} sectors)"
        )
        print(
            f"  sd0a: type=0x{PTYPE_BSDFFS:02x} start={args.align_sectors} "
            f"sectors={root_secs} ({args.root_mb} MiB)"
        )
        if swap_secs > 0:
            print(
                f"  sd0b: type=0x{PTYPE_SWAP:02x} start={args.align_sectors + root_secs} "
                f"sectors={swap_secs} ({args.swap_mb} MiB)"
            )
    finally:
        if os.path.exists(tmp_ffs):
            os.unlink(tmp_ffs)

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
