#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate compact classic X11 BDF bitmap fonts, fonts.dir, and fonts.alias."""

import argparse
import re
from pathlib import Path
from typing import List


def parse_font8x8(header_path: Path) -> List[List[int]]:
    text = header_path.read_text()
    rows: List[List[int]] = []
    for m in re.finditer(r"\{((?:0x[0-9a-fA-F]{2}\s*,?\s*){8})\}", text):
        vals = [int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]{2}", m.group(1))]
        if len(vals) == 8:
            rows.append(vals)
    if len(rows) < 95:
        raise RuntimeError(f"Expected 95 glyphs in {header_path}, found {len(rows)}")
    return rows[:95]


def scale_glyph_6x13(g8x8: List[int]) -> List[int]:
    out = []
    for y in range(13):
        sy = min(7, (y * 8) // 13)
        src = g8x8[sy]
        dst = 0
        for x in range(6):
            sx = min(7, (x * 8) // 6)
            if (src >> (7 - sx)) & 1:
                dst |= 1 << (7 - x)
        out.append(dst)
    return out


def scale_glyph_8x16(g8x8: List[int]) -> List[int]:
    return [g8x8[y >> 1] for y in range(16)]


def scale_glyph_9x15(g8x8: List[int]) -> List[int]:
    out = []
    for y in range(15):
        sy = min(7, (y * 8) // 15)
        src = g8x8[sy]
        # Bold: OR pixel with 1-px right neighbor -> 9 bits shifted cleanly into uint16
        wide = ((src << 8) | ((src << 7) & 0xff00))
        out.append((wide >> 8) & 0xff)
        out.append(wide & 0xff)
    return out


def write_bdf(path: Path, xlfd: str, w: int, h: int, asc: int, desc: int,
              glyph_rows_fn, glyphs_8x8: List[List[int]], wide16: bool = False) -> None:
    lines = [
        "STARTFONT 2.1",
        f"FONT {xlfd}",
        f"SIZE {h} 75 75",
        f"FONTBOUNDINGBOX {w} {h} 0 {-desc}",
        "STARTPROPERTIES 3",
        f"FONT_ASCENT {asc}",
        f"FONT_DESCENT {desc}",
        "DEFAULT_CHAR 32",
        "ENDPROPERTIES",
        f"CHARS {len(glyphs_8x8)}",
    ]
    for idx, g8 in enumerate(glyphs_8x8):
        enc = 32 + idx
        rows = glyph_rows_fn(g8)
        lines.extend([
            f"STARTCHAR C{enc:03d}",
            f"ENCODING {enc}",
            f"SWIDTH {w * 100} 0",
            f"DWIDTH {w} 0",
            f"BBX {w} {h} 0 {-desc}",
            "BITMAP",
        ])
        if wide16:
            for i in range(0, len(rows), 2):
                lines.append(f"{rows[i]:02X}{rows[i+1]:02X}")
        else:
            for r in rows:
                lines.append(f"{r:02X}")
        lines.append("ENDCHAR")
    lines.append("ENDFONT")
    path.write_text("\n".join(lines) + "\n")


def write_cursor_bdf(path: Path, xlfd: str) -> None:
    left_ptr = [
        0x8000, 0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00,
        0xFC00, 0xD800, 0x9800, 0x0C00, 0x0C00, 0x0600, 0x0600, 0x0000,
    ]
    left_ptr_m = [
        0xC000, 0xE000, 0xF000, 0xF800, 0xFC00, 0xFE00, 0xFF00, 0xFF80,
        0xFFC0, 0xFE00, 0xFC00, 0xDE00, 0x1E00, 0x0F00, 0x0F00, 0x0600,
    ]
    xterm_b = [
        0x0E00, 0x0400, 0x0400, 0x0400, 0x0400, 0x0400, 0x0400, 0x0400,
        0x0400, 0x0400, 0x0400, 0x0400, 0x0400, 0x0400, 0x0400, 0x0E00,
    ]
    cross_b = [
        0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0xFFFE,
        0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0100, 0x0000,
    ]
    entries = []
    for code in range(0, 156, 2):
        if code == 152:
            bmp, msk = xterm_b, xterm_b
        elif code in (34, 130):
            bmp, msk = cross_b, cross_b
        else:
            bmp, msk = left_ptr, left_ptr_m
        entries.append((code, bmp))
        entries.append((code + 1, msk))

    lines = [
        "STARTFONT 2.1",
        f"FONT {xlfd}",
        "SIZE 16 75 75",
        "FONTBOUNDINGBOX 16 16 0 -2",
        "STARTPROPERTIES 3",
        "FONT_ASCENT 14",
        "FONT_DESCENT 2",
        "DEFAULT_CHAR 68",
        "ENDPROPERTIES",
        f"CHARS {len(entries)}",
    ]
    for enc, rows in entries:
        lines.extend([
            f"STARTCHAR cur{enc}",
            f"ENCODING {enc}",
            "SWIDTH 1000 0",
            "DWIDTH 16 0",
            "BBX 16 16 0 -2",
            "BITMAP",
        ])
        for v in rows:
            lines.append(f"{v:04X}")
        lines.append("ENDCHAR")
    lines.append("ENDFONT")
    path.write_text("\n".join(lines) + "\n")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--header", required=True)
    ap.add_argument("--outdir", required=True)
    args = ap.parse_args()

    out = Path(args.outdir)
    out.mkdir(parents=True, exist_ok=True)
    g8 = parse_font8x8(Path(args.header))

    xlfd_6x13 = "-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso8859-1"
    xlfd_8x16 = "-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso8859-1"
    xlfd_9x15 = "-misc-fixed-bold-r-normal--15-140-75-75-c-90-iso8859-1"
    xlfd_cur = "-adobe-cursor-medium-r-normal--16-160-75-75-p-160-sun-fontspecific"

    write_bdf(out / "6x13.bdf", xlfd_6x13, 6, 13, 11, 2, scale_glyph_6x13, g8)
    write_bdf(out / "8x16.bdf", xlfd_8x16, 8, 16, 13, 3, scale_glyph_8x16, g8)
    write_bdf(out / "9x15.bdf", xlfd_9x15, 9, 15, 12, 3, scale_glyph_9x15, g8, wide16=True)
    write_cursor_bdf(out / "cursor.bdf", xlfd_cur)

    (out / "fonts.dir").write_text(
        "4\n"
        f"6x13.bdf {xlfd_6x13}\n"
        f"8x16.bdf {xlfd_8x16}\n"
        f"9x15.bdf {xlfd_9x15}\n"
        f"cursor.bdf {xlfd_cur}\n"
    )
    (out / "fonts.alias").write_text(
        f"fixed {xlfd_6x13}\n"
        f"6x13 {xlfd_6x13}\n"
        f"8x16 {xlfd_8x16}\n"
        f"9x15 {xlfd_9x15}\n"
        f"7x14 {xlfd_8x16}\n"
        f"10x20 {xlfd_9x15}\n"
        f"variable {xlfd_9x15}\n"
        f"cursor {xlfd_cur}\n"
        f"-misc-fixed-medium-r-normal--13-120-75-75-c-60-iso10646-1 {xlfd_6x13}\n"
        f"-misc-fixed-medium-r-normal--16-160-75-75-c-80-iso10646-1 {xlfd_8x16}\n"
        f"-misc-fixed-bold-r-normal--15-140-75-75-c-90-iso10646-1 {xlfd_9x15}\n"
        f"-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso8859-1 {xlfd_6x13}\n"
        f"-adobe-helvetica-medium-r-normal--12-120-75-75-p-67-iso10646-1 {xlfd_6x13}\n"
        f"-adobe-helvetica-bold-r-normal--12-120-75-75-p-70-iso8859-1 {xlfd_9x15}\n"
        f"-adobe-helvetica-bold-r-normal--12-120-75-75-p-70-iso10646-1 {xlfd_9x15}\n"
        f"-adobe-helvetica-medium-r-normal--14-140-75-75-p-77-iso8859-1 {xlfd_8x16}\n"
        f"-adobe-helvetica-medium-r-normal--14-140-75-75-p-77-iso10646-1 {xlfd_8x16}\n"
        f"-adobe-helvetica-bold-r-normal--14-140-75-75-p-82-iso8859-1 {xlfd_9x15}\n"
        f"-adobe-helvetica-bold-r-normal--14-140-75-75-p-82-iso10646-1 {xlfd_9x15}\n"
        f"-adobe-helvetica-medium-o-normal--12-120-75-75-p-67-iso8859-1 {xlfd_6x13}\n"
        f"-adobe-helvetica-medium-o-normal--12-120-75-75-p-67-iso10646-1 {xlfd_6x13}\n"
        f"-adobe-times-medium-r-normal--12-120-75-75-p-64-iso8859-1 {xlfd_6x13}\n"
        f"-adobe-times-medium-r-normal--12-120-75-75-p-64-iso10646-1 {xlfd_6x13}\n"
        f"-adobe-times-bold-r-normal--12-120-75-75-p-67-iso8859-1 {xlfd_9x15}\n"
        f"-adobe-times-bold-r-normal--12-120-75-75-p-67-iso10646-1 {xlfd_9x15}\n"
        f"-adobe-courier-medium-r-normal--12-120-75-75-m-70-iso8859-1 {xlfd_6x13}\n"
        f"-adobe-courier-medium-r-normal--12-120-75-75-m-70-iso10646-1 {xlfd_6x13}\n"
        f"-adobe-courier-bold-r-normal--12-120-75-75-m-70-iso8859-1 {xlfd_9x15}\n"
        f"-adobe-courier-bold-r-normal--12-120-75-75-m-70-iso10646-1 {xlfd_9x15}\n"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
