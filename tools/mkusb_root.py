#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a 4-partition bootable MBR + 4.4BSD FFS USB disk image for PanoBSD.

Default layout (3700 MiB total, fits all commercial 4 GB USB sticks):
  sd0a (MBR 1, 0xB7, active):  256 MiB /
  sd0b (MBR 2, 0xB8):          128 MiB swap
  sd0c (MBR 3, 0xB7):         1536 MiB /home
  sd0d (MBR 4, 0xB7):   remainder (~1779 MiB) /usr
"""

import argparse
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path
from typing import Dict, List, Optional, Tuple

SECTOR_SIZE = 512
PTYPE_BSDFFS = 0xB7
PTYPE_SWAP = 0xB8

USB_FSTAB = """\
# PanoBSD USB filesystem table (MBR sd0a=/, sd0b=swap, sd0c=/home, sd0d=/usr)
/dev/sd0a\t/\tufs\trw\t1\t1
/dev/sd0b\tnone\tswap\tsw\t0\t0
/dev/sd0d\t/usr\tufs\trw\t1\t2
/dev/sd0c\t/home\tufs\trw\t1\t2
"""


def parse_manifest(path: Path) -> List[Tuple[str, str, Dict[str, str]]]:
    entries: List[Tuple[str, str, Dict[str, str]]] = []
    cur_kind: Optional[str] = None
    cur_path: Optional[str] = None
    cur_attrs: Dict[str, str] = {}

    def flush() -> None:
        nonlocal cur_kind, cur_path, cur_attrs
        if cur_kind is not None and cur_path is not None:
            entries.append((cur_kind, cur_path, cur_attrs))
        cur_kind = None
        cur_path = None
        cur_attrs = {}

    for raw in path.read_text().splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split(None, 1)
        kw = parts[0]
        val = parts[1] if len(parts) > 1 else ""
        if kw in ("default", "owner", "group", "dirmode", "filemode"):
            continue
        if kw in ("dir", "file", "symlink", "link", "bdev", "cdev"):
            flush()
            cur_kind = kw
            cur_path = val
        elif kw in ("mode", "target", "major", "minor"):
            cur_attrs[kw] = val
    flush()
    return entries


def strip_prefix(vfs_path: str, prefix: str) -> str:
    if vfs_path == prefix:
        return "/"
    return vfs_path[len(prefix) :]


def write_partition_manifest(
    out_path: Path,
    entries: List[Tuple[str, str, Dict[str, str]]],
    mode_by_path: Dict[str, str],
) -> None:
    lines = [
        "# Auto-generated PanoBSD partition FFS manifest",
        "",
        "default",
        "owner 0",
        "group 0",
        "dirmode 0755",
        "filemode 0644",
        "",
    ]
    seen_files = set()
    for kind, vpath, attrs in entries:
        if kind == "dir":
            lines.append(f"dir {vpath}")
            lines.append(f"mode {attrs.get('mode', '0755')}")
        elif kind == "file":
            seen_files.add(vpath)
            lines.append(f"file {vpath}")
            lines.append(f"mode {attrs.get('mode', '0644')}")
        elif kind == "symlink":
            lines.append(f"symlink {vpath}")
            lines.append(f"target {attrs['target']}")
            lines.append(f"mode {attrs.get('mode', '0777')}")
        elif kind == "link":
            tgt = attrs["target"]
            if tgt in seen_files:
                lines.append(f"link {vpath}")
                lines.append(f"target {tgt}")
            else:
                # Target lies outside this partition or wasn't emitted yet; materialize as regular file.
                seen_files.add(vpath)
                lines.append(f"file {vpath}")
                lines.append(f"mode {mode_by_path.get(tgt, attrs.get('mode', '0755'))}")
        elif kind in ("bdev", "cdev"):
            lines.append(f"{kind} {vpath}")
            lines.append(f"mode {attrs['mode']}")
            lines.append(f"major {attrs['major']}")
            lines.append(f"minor {attrs['minor']}")
    lines.append("")
    out_path.write_text("\n".join(lines))


def link_or_copy(src: Path, dst: Path) -> None:
    if dst.exists() or dst.is_symlink():
        dst.unlink()
    try:
        os.link(src, dst)
    except OSError:
        shutil.copy2(src, dst)


def stage_split_trees(
    rootfs: Path,
    manifest_entries: List[Tuple[str, str, Dict[str, str]]],
    stage_base: Path,
) -> Tuple[Path, Path, Path, Path, Path, Path]:
    root_dir = stage_base / "root_fs"
    home_dir = stage_base / "home_fs"
    usr_dir = stage_base / "usr_fs"
    root_dir.mkdir(parents=True, exist_ok=True)
    home_dir.mkdir(parents=True, exist_ok=True)
    usr_dir.mkdir(parents=True, exist_ok=True)

    root_entries: List[Tuple[str, str, Dict[str, str]]] = []
    home_entries: List[Tuple[str, str, Dict[str, str]]] = []
    usr_entries: List[Tuple[str, str, Dict[str, str]]] = []
    all_modes: Dict[str, str] = {}
    for kind, vpath, attrs in manifest_entries:
        if kind == "file":
            all_modes[vpath] = attrs.get("mode", "0644")

    for kind, vpath, attrs in manifest_entries:
        if kind in ("bdev", "cdev"):
            root_entries.append((kind, vpath, attrs))
            continue

        if vpath == "/usr" or vpath == "/home":
            # Keep empty /usr and /home mountpoints on root (sd0a).
            root_entries.append(("dir", vpath, {"mode": attrs.get("mode", "0755")}))
            (root_dir / vpath.lstrip("/")).mkdir(parents=True, exist_ok=True)
            continue

        if vpath.startswith("/usr/"):
            sub_vpath = strip_prefix(vpath, "/usr")
            src_fp = rootfs / vpath.lstrip("/")
            dst_fp = usr_dir / sub_vpath.lstrip("/")
            new_attrs = dict(attrs)
            if kind == "link" and attrs["target"].startswith("/usr/"):
                new_attrs["target"] = strip_prefix(attrs["target"], "/usr")
            if kind == "dir":
                dst_fp.mkdir(parents=True, exist_ok=True)
            elif kind == "symlink":
                dst_fp.parent.mkdir(parents=True, exist_ok=True)
                os.symlink(attrs["target"], dst_fp)
            elif kind in ("file", "link"):
                dst_fp.parent.mkdir(parents=True, exist_ok=True)
                if kind == "link" and not attrs["target"].startswith("/usr/"):
                    shutil.copy2(src_fp, dst_fp)
                else:
                    link_or_copy(src_fp, dst_fp)
            usr_entries.append((kind, sub_vpath, new_attrs))
            all_modes[sub_vpath] = all_modes.get(vpath, "0755")
            continue

        if vpath.startswith("/home/"):
            sub_vpath = strip_prefix(vpath, "/home")
            src_fp = rootfs / vpath.lstrip("/")
            dst_fp = home_dir / sub_vpath.lstrip("/")
            new_attrs = dict(attrs)
            if kind == "link" and attrs["target"].startswith("/home/"):
                new_attrs["target"] = strip_prefix(attrs["target"], "/home")
            if kind == "dir":
                dst_fp.mkdir(parents=True, exist_ok=True)
            elif kind == "symlink":
                dst_fp.parent.mkdir(parents=True, exist_ok=True)
                os.symlink(attrs["target"], dst_fp)
            elif kind in ("file", "link"):
                dst_fp.parent.mkdir(parents=True, exist_ok=True)
                link_or_copy(src_fp, dst_fp)
            home_entries.append((kind, sub_vpath, new_attrs))
            all_modes[sub_vpath] = all_modes.get(vpath, "0644")
            continue

        src_fp = rootfs / vpath.lstrip("/")
        dst_fp = root_dir / vpath.lstrip("/")
        if kind == "dir":
            dst_fp.mkdir(parents=True, exist_ok=True)
        elif kind == "symlink":
            dst_fp.parent.mkdir(parents=True, exist_ok=True)
            os.symlink(attrs["target"], dst_fp)
        elif kind in ("file", "link"):
            dst_fp.parent.mkdir(parents=True, exist_ok=True)
            if vpath == "/etc/fstab":
                dst_fp.write_text(USB_FSTAB)
                os.chmod(dst_fp, 0o644)
            else:
                link_or_copy(src_fp, dst_fp)
        root_entries.append((kind, vpath, attrs))

    # Guarantee /usr, /home, and USB /etc/fstab exist on root slice even if omitted in input manifest.
    for mp in ("/usr", "/home"):
        if not any(k == "dir" and p == mp for k, p, _ in root_entries):
            root_entries.append(("dir", mp, {"mode": "0755"}))
            (root_dir / mp.lstrip("/")).mkdir(parents=True, exist_ok=True)
    if not any(k == "file" and p == "/etc/fstab" for k, p, _ in root_entries):
        (root_dir / "etc").mkdir(parents=True, exist_ok=True)
        (root_dir / "etc" / "fstab").write_text(USB_FSTAB)
        os.chmod(root_dir / "etc" / "fstab", 0o644)
        root_entries.append(("file", "/etc/fstab", {"mode": "0644"}))

    root_man = stage_base / "root.manifest"
    home_man = stage_base / "home.manifest"
    usr_man = stage_base / "usr.manifest"
    write_partition_manifest(root_man, root_entries, all_modes)
    write_partition_manifest(home_man, home_entries, all_modes)
    write_partition_manifest(usr_man, usr_entries, all_modes)
    return root_dir, root_man, home_dir, home_man, usr_dir, usr_man


def copy_sparse(src_path: Path, out_f, dst_offset: int, chunk_bytes: int = 1024 * 1024) -> None:
    zero_block = b"\x00" * chunk_bytes
    pos = dst_offset
    with open(src_path, "rb") as src_f:
        while True:
            buf = src_f.read(chunk_bytes)
            if not buf:
                break
            is_zero = (buf == zero_block) if len(buf) == chunk_bytes else not any(buf)
            if not is_zero:
                out_f.seek(pos)
                out_f.write(buf)
            pos += len(buf)


def build_ffs(ufstool: str, kbytes: int, manifest: Path, src_dir: Path, out_img: Path, part_secs: int) -> None:
    subprocess.run(
        [
            ufstool,
            "--new",
            f"--size={kbytes}",
            f"--manifest={manifest}",
            str(out_img),
            str(src_dir),
        ],
        check=True,
    )
    subprocess.run([ufstool, "--check", str(out_img)], check=True)
    ffs_size = out_img.stat().st_size
    max_bytes = part_secs * SECTOR_SIZE
    if ffs_size > max_bytes:
        raise SystemExit(f"Generated FFS {out_img} ({ffs_size} B) exceeds partition ({max_bytes} B)")


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Build 4-partition MBR USB image with 4.4BSD FFS slices (/, swap, /home, /usr)."
    )
    ap.add_argument("--ufstool", required=True, help="Path to host build/ufstool")
    ap.add_argument("--manifest", required=True, help="Path to ufstool rootfs_full manifest")
    ap.add_argument("--rootfs", required=True, help="Path to populated rootfs_full directory")
    ap.add_argument("--output", default="build/panobsd_usb.img", help="Output disk image path")
    ap.add_argument("--total-mb", type=int, default=3700, help="Total USB image size in MiB")
    ap.add_argument("--root-mb", type=int, default=256, help="Root FFS (sd0a) size in MiB")
    ap.add_argument("--swap-mb", type=int, default=128, help="Swap (sd0b) size in MiB")
    ap.add_argument("--home-mb", type=int, default=1536, help="/home FFS (sd0c) size in MiB")
    ap.add_argument(
        "--align-sectors", type=int, default=2048, help="Starting LBA for slice a (512B sectors)"
    )
    args = ap.parse_args()

    if args.root_mb < 16:
        raise SystemExit("--root-mb must be >= 16")
    if args.swap_mb < 0:
        raise SystemExit("--swap-mb must be >= 0")
    if args.home_mb < 16:
        raise SystemExit("--home-mb must be >= 16")
    if args.align_sectors < 2 or (args.align_sectors & 1):
        raise SystemExit("--align-sectors must be even and >= 2")

    total_secs = args.total_mb * 2048
    root_start = args.align_sectors
    root_secs = args.root_mb * 2048
    swap_start = root_start + root_secs
    swap_secs = args.swap_mb * 2048
    home_start = swap_start + swap_secs
    home_secs = args.home_mb * 2048
    usr_start = home_start + home_secs
    usr_secs = total_secs - usr_start

    if usr_secs < 64 * 2048:
        raise SystemExit(
            f"Remaining /usr space ({usr_secs // 2048} MiB) too small; increase --total-mb"
        )

    total_bytes = total_secs * SECTOR_SIZE
    out_path = Path(args.output).resolve()
    out_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_entries = parse_manifest(Path(args.manifest))

    with tempfile.TemporaryDirectory(prefix="panobsd_usb_", dir=str(out_path.parent)) as tmp_str:
        tmp_base = Path(tmp_str)
        root_dir, root_man, home_dir, home_man, usr_dir, usr_man = stage_split_trees(
            Path(args.rootfs), manifest_entries, tmp_base
        )

        root_ffs = tmp_base / "sd0a_root.ffs"
        home_ffs = tmp_base / "sd0c_home.ffs"
        usr_ffs = tmp_base / "sd0d_usr.ffs"

        build_ffs(args.ufstool, root_secs // 2, root_man, root_dir, root_ffs, root_secs)
        build_ffs(args.ufstool, home_secs // 2, home_man, home_dir, home_ffs, home_secs)
        build_ffs(args.ufstool, usr_secs // 2, usr_man, usr_dir, usr_ffs, usr_secs)

        mbr = bytearray(SECTOR_SIZE)
        parts = [
            (0x80, PTYPE_BSDFFS, root_start, root_secs),
            (0x00, PTYPE_SWAP, swap_start, swap_secs),
            (0x00, PTYPE_BSDFFS, home_start, home_secs),
            (0x00, PTYPE_BSDFFS, usr_start, usr_secs),
        ]
        for idx, (bootable, ptype, start_lba, nsecs) in enumerate(parts):
            if nsecs == 0:
                continue
            struct.pack_into(
                "<BBBBBBBBII",
                mbr,
                446 + idx * 16,
                bootable,
                0,
                0,
                0,
                ptype,
                0,
                0,
                0,
                start_lba,
                nsecs,
            )
        mbr[510] = 0x55
        mbr[511] = 0xAA

        with open(out_path, "wb") as out_f:
            out_f.truncate(total_bytes)
            out_f.seek(0)
            out_f.write(mbr)
            copy_sparse(root_ffs, out_f, root_start * SECTOR_SIZE)
            copy_sparse(home_ffs, out_f, home_start * SECTOR_SIZE)
            copy_sparse(usr_ffs, out_f, usr_start * SECTOR_SIZE)

    # Verify all three FFS slices directly via MBR offsets inside the final disk image.
    for pnum in (1, 3, 4):
        subprocess.run([args.ufstool, "--check", f"--partition={pnum}", str(out_path)], check=True)

    print(
        f"USB image {args.output}: {args.total_mb} MiB ({total_bytes} bytes, {total_secs} sectors)"
    )
    print(f"  sd0a (/):     type=0x{PTYPE_BSDFFS:02x} start={root_start} sectors={root_secs} ({root_secs // 2048} MiB)")
    print(f"  sd0b (swap):  type=0x{PTYPE_SWAP:02x} start={swap_start} sectors={swap_secs} ({swap_secs // 2048} MiB)")
    print(f"  sd0c (/home): type=0x{PTYPE_BSDFFS:02x} start={home_start} sectors={home_secs} ({home_secs // 2048} MiB)")
    print(f"  sd0d (/usr):  type=0x{PTYPE_BSDFFS:02x} start={usr_start} sectors={usr_secs} ({usr_secs // 2048} MiB)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
