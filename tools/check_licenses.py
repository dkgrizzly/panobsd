#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify GPLv3 license hygiene across first-party PanoBSD gateware, boot, sim, and tool files."""

import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCAN_SUBDIRS = ("rtl", "boot", "sim", "tools")
CHECK_EXTS = {".v", ".vh", ".sv", ".c", ".h", ".py", ".sh"}
SKIP_DIRS = {"build", "obj_dir", ".git", "third_party", "__pycache__"}

REQUIRED_SPDX = "SPDX-License-Identifier: GPL-3.0-or-later"
FORBIDDEN_PATTERNS = [
    "GNU General Public License," + " version 2",
    "GNU General Public License" + " version 2",
    "version 2," + " as published by the Free Software Foundation",
    "GPL-" + "2.0-only",
]


def main() -> int:
    errors = []
    checked = 0

    if not os.path.isfile(os.path.join(ROOT, "LICENSE.GPL3")):
        errors.append("Missing top-level LICENSE.GPL3 file")

    for sub in SCAN_SUBDIRS:
        sub_root = os.path.join(ROOT, sub)
        if not os.path.isdir(sub_root):
            errors.append(f"Missing required PanoBSD directory: {sub}/")
            continue
        for dirpath, dirnames, filenames in os.walk(sub_root):
            dirnames[:] = [d for d in dirnames if d not in SKIP_DIRS]
            for fname in sorted(filenames):
                _, ext = os.path.splitext(fname)
                if ext not in CHECK_EXTS:
                    continue
                fpath = os.path.join(dirpath, fname)
                rel = os.path.relpath(fpath, ROOT)
                checked += 1
                with open(fpath, "r", encoding="utf-8", errors="replace") as f:
                    head = f.read(4096)
                if REQUIRED_SPDX not in head:
                    errors.append(f"{rel}: missing '{REQUIRED_SPDX}'")
                for pat in FORBIDDEN_PATTERNS:
                    if pat in head:
                        errors.append(f"{rel}: contains forbidden GPLv2-only text '{pat}'")

    if errors:
        for err in errors:
            print(f"ERROR: {err}", file=sys.stderr)
        return 1

    print(f"License check OK: {checked} first-party PanoBSD source files verified GPL-3.0-or-later.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
