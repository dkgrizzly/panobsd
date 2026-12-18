#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build all available PanoBSD userland libraries and programs into build/rootfs_full."""

import concurrent.futures
import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Dict, List, Optional, Set, Tuple

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
UBUILD = BUILD / "userland_full"
SYSROOT = BUILD / "sysroot"
SYSLIB = SYSROOT / "usr" / "lib"
SYSINC = SYSROOT / "usr" / "include"
ROOTFS_CORE = BUILD / "rootfs"
ROOTFS_FULL = BUILD / "rootfs_full"

RV_PREFIX = os.environ.get("RVPREFIX", "riscv64-unknown-elf-")
CC = f"{RV_PREFIX}gcc"
AR = f"{RV_PREFIX}ar"
RANLIB = f"{RV_PREFIX}ranlib"
STRIP = f"{RV_PREFIX}strip"

RV_FLAGS = [
    "-march=rv32imac_zba_zbb_zbs_zicsr_zifencei",
    "-mabi=ilp32",
]
UCFLAGS = RV_FLAGS + [
    "-Os",
    "-fno-builtin",
    "-fno-pic",
    "-fno-stack-protector",
    "-fcommon",
    "-std=gnu89",
    "-nostdinc",
    f"-I{SYSINC}",
    f"-I{ROOT / 'lib' / 'libc' / 'riscv'}",
    "-D__DBINTERFACE_PRIVATE",
    "-DNLS=0",
    "-DNO_YP",
    "-D__BSD_VISIBLE=1",
    "-ffunction-sections",
    "-fdata-sections",
    "-Wall",
    "-Wno-implicit-int",
    "-Wno-implicit-function-declaration",
    "-Wno-return-type",
    "-Wno-pointer-sign",
    "-Wno-format",
    "-Wno-unused",
    "-Wno-char-subscripts",
    "-Wno-parentheses",
]
ULDFLAGS = RV_FLAGS + [
    "-nostdlib",
    "-static",
    "-Wl,-z,max-page-size=4096,-z,common-page-size=4096",
    "-Wl,--gc-sections",
    f"-L{SYSLIB}",
    "-T",
    str(ROOT / "lib" / "csu" / "riscv" / "elf32-riscv.ld"),
]

# Core binaries validated for PanoBSD hardware (never overwrite from generic dirs).
PROTECTED_BINS = {
    "/bin/sh",
    "/bin/cat",
    "/bin/cp",
    "/bin/dd",
    "/bin/df",
    "/bin/echo",
    "/bin/kill",
    "/bin/ls",
    "/bin/mkdir",
    "/bin/mv",
    "/bin/pwd",
    "/bin/rm",
    "/bin/sleep",
    "/bin/stty",
    "/bin/sync",
    "/bin/test",
    "/bin/[",
    "/sbin/dhclient",
    "/sbin/fdisk",
    "/sbin/fsck",
    "/sbin/fsck_ffs",
    "/sbin/ifconfig",
    "/sbin/init",
    "/sbin/mount",
    "/sbin/mount_nfs",
    "/sbin/newfs",
    "/sbin/ping",
    "/sbin/rcorder",
    "/sbin/reboot",
    "/sbin/route",
    "/sbin/swapon",
    "/sbin/umount",
    "/usr/bin/bootargs",
    "/usr/bin/audtest",
    "/usr/bin/cryptotest",
    "/usr/bin/fbhead",
    "/usr/bin/fbtest",
    "/usr/bin/mixer",
    "/usr/bin/nettest",
    "/usr/bin/sdtest",
    "/usr/bin/uname",
    "/usr/libexec/getty",
    "/usr/libexec/telnetd",
}

SKIP_DIRS = {
    ("bin", "ash"),            # duplicate of core /bin/sh
    ("usr.bin", "grep"),       # handled via subdir usr.bin/grep/egrep
    ("usr.bin", "diff"),       # handled via subdir usr.bin/diff/{diff,diff3}
    ("usr.bin", "vi"),         # handled via subdir usr.bin/vi/common
    ("usr.sbin", "timed"),     # handled via subdirs usr.sbin/timed/{timed,timedc}
    ("games", "xneko"),        # X11
    ("games", "xroach"),       # X11
}

EXTRA_SUBDIRS = {
    ("bin", None): [],
    ("sbin", None): [],
    ("usr.bin", None): ["grep/egrep", "diff/diff", "diff/diff3", "vi/common"],
    ("usr.sbin", None): ["timed/timed", "timed/timedc"],
    ("libexec", None): [],
    ("games", None): [],
}

MAX_WORKERS = max(4, os.cpu_count() or 4)


def run(cmd: List[str], cwd: Optional[Path] = None, check: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=check,
    )


def compile_obj(src: Path, obj: Path, extra_cflags: List[str]) -> Tuple[bool, str]:
    obj.parent.mkdir(parents=True, exist_ok=True)
    if obj.exists() and obj.stat().st_mtime >= src.stat().st_mtime:
        return True, ""
    cmd = [CC] + UCFLAGS + extra_cflags + ["-c", str(src), "-o", str(obj)]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if res.returncode != 0:
        return False, f"compile {src}: {res.stdout}"
    return True, ""


def build_static_lib(
    name: str,
    srcs: List[Path],
    extra_cflags: List[str],
    headers: Optional[List[Tuple[Path, str]]] = None,
    aliases: Optional[List[str]] = None,
) -> None:
    if headers:
        for hsrc, dst_name in headers:
            if hsrc.exists():
                dst = SYSINC / dst_name
                dst.parent.mkdir(parents=True, exist_ok=True)
                if dst.is_symlink():
                    dst.unlink()
                shutil.copy2(hsrc, dst)

    obj_root = UBUILD / "libobjs" / name
    objs: List[Path] = []
    tasks = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=MAX_WORKERS) as ex:
        for src in srcs:
            rel = src.relative_to(ROOT) if src.is_relative_to(ROOT) else src.name
            obj = obj_root / Path(str(rel).lstrip("/")).with_suffix(".o")
            objs.append(obj)
            tasks.append(ex.submit(compile_obj, src, obj, extra_cflags))
        for fut in concurrent.futures.as_completed(tasks):
            ok, msg = fut.result()
            if not ok:
                raise RuntimeError(f"library {name} failed:\n{msg}")

    lib_path = SYSLIB / f"lib{name}.a"
    if lib_path.exists():
        lib_path.unlink()
    run([AR, "rcs", str(lib_path)] + [str(o) for o in objs])
    run([RANLIB, str(lib_path)])
    for alias in (aliases or []):
        ap = SYSLIB / f"lib{alias}.a"
        shutil.copy2(lib_path, ap)
    print(f"Built lib{name}.a ({len(srcs)} objs)")


def build_all_libs() -> None:
    # 1. Core sysroot via userland.mk
    subprocess.run(
        [
            "make",
            "-C",
            str(ROOT),
            "-f",
            "userland/userland.mk",
            f"TOPDIR={ROOT}",
            f"UBUILD={BUILD / 'userland'}",
            "userland",
        ],
        check=True,
    )

    # 2. libm
    libm_dir = ROOT / "lib" / "libm"
    libm_srcs = []
    for sub, names in [
        (
            "common_source",
            [
                "acosh.c", "asincos.c", "asinh.c", "atan.c", "atanh.c", "cosh.c",
                "erf.c", "exp.c", "exp__E.c", "expm1.c", "floor.c", "fmod.c",
                "gamma.c", "lgamma.c", "j0.c", "j1.c", "jn.c", "log.c",
                "log10.c", "log1p.c", "log__L.c", "pow.c", "sinh.c", "tanh.c",
            ],
        ),
        ("common", ["atan2.c", "sincos.c", "tan.c"]),
        ("ieee", ["cabs.c", "cbrt.c", "support.c"]),
    ]:
        for n in names:
            libm_srcs.append(libm_dir / sub / n)
    build_static_lib(
        "m",
        libm_srcs,
        [f"-I{libm_dir / 'common_source'}", f"-I{libm_dir / 'common'}", "-Dnational"],
    )

    # 3. libtermcap (+ libtermlib)
    lt_dir = ROOT / "lib" / "libterm"
    build_static_lib(
        "termcap",
        [lt_dir / "termcap.c", lt_dir / "tgoto.c", lt_dir / "tputs.c"],
        [f"-I{lt_dir}", "-DCM_N", "-DCM_GT", "-DCM_B", "-DCM_D"],
        aliases=["termlib"],
    )

    # 4. libocurses (+ libcurses)
    lo_dir = ROOT / "lib" / "libocurses"
    lo_srcs = [
        lo_dir / s
        for s in [
            "addbytes.c", "addch.c", "addnstr.c", "box.c", "clear.c", "clrtobot.c",
            "clrtoeol.c", "cr_put.c", "ctrace.c", "cur_hash.c", "curses.c",
            "delch.c", "deleteln.c", "delwin.c", "erase.c", "fullname.c",
            "getch.c", "getstr.c", "id_subwins.c", "idlok.c", "initscr.c",
            "insch.c", "insertln.c", "longname.c", "move.c", "mvwin.c",
            "newwin.c", "overlay.c", "overwrite.c", "printw.c", "putchar.c",
            "refresh.c", "scanw.c", "scroll.c", "setterm.c", "standout.c",
            "toucholap.c", "touchwin.c", "tscroll.c", "tstp.c", "tty.c", "unctrl.c",
        ]
    ]
    build_static_lib(
        "ocurses",
        lo_srcs,
        [f"-I{lo_dir}", "-D_CURSES_PRIVATE", "-DOLD_CURSES"],
        headers=[(lo_dir / "curses.h", "curses.h"), (lo_dir / "ocurses.h", "ocurses.h")],
        aliases=["curses"],
    )

    # 5. libcompat
    lc_dir = ROOT / "lib" / "libcompat"
    lc_srcs = [
        lc_dir / "4.3" / "cfree.c",
        lc_dir / "4.3" / "lsearch.c",
        lc_dir / "4.3" / "rexec.c",
        lc_dir / "4.3" / "re_comp.c",
        lc_dir / "4.3" / "insque.c",
        lc_dir / "4.3" / "remque.c",
        lc_dir / "4.4" / "cuserid.c",
        lc_dir / "regexp" / "regerror.c",
        lc_dir / "regexp" / "regexp.c",
        lc_dir / "regexp" / "regsub.c",
    ]
    build_static_lib(
        "compat",
        [p for p in lc_srcs if p.exists()],
        ["-DLIBC_SCCS", "-DSYSLIBC_SCCS", f"-I{lc_dir / 'regexp'}"],
        headers=[(lc_dir / "regexp" / "regexp.h", "regexp.h")],
    )

    # 6. libz
    lz_dir = ROOT / "lib" / "libz"
    lz_srcs = [
        lz_dir / s
        for s in [
            "adler32.c", "compress.c", "crc32.c", "deflate.c", "gzio.c",
            "infback.c", "inffast.c", "inflate.c", "inftrees.c", "trees.c",
            "uncompr.c", "zutil.c",
        ]
    ]
    build_static_lib(
        "z",
        lz_srcs,
        [f"-I{lz_dir}", "-DHAVE_STRERROR", "-DHAVE_MEMCPY", "-DHAS_vsnprintf", "-DHAS_snprintf"],
        headers=[(lz_dir / "zlib.h", "zlib.h"), (lz_dir / "zconf.h", "zconf.h")],
    )

    # 7. libl (+ libfl) & liby
    ll_dir = ROOT / "lib" / "libl"
    build_static_lib("l", [ll_dir / "libmain.c", ll_dir / "libyywrap.c"], [], aliases=["fl"])
    ly_dir = ROOT / "lib" / "liby"
    build_static_lib("y", [ly_dir / "main.c", ly_dir / "yyerror.c"], [])

    # 8. libedit
    le_dir = ROOT / "lib" / "libedit"
    le_gen = UBUILD / "libedit_gen"
    le_gen.mkdir(parents=True, exist_ok=True)
    asrc = [str(le_dir / "vi.c"), str(le_dir / "emacs.c"), str(le_dir / "common.c")]
    ahdr = ["vi.h", "emacs.h", "common.h"]
    osrcs = [
        "chared.c", "common.c", "el.c", "emacs.c", "hist.c", "key.c", "map.c",
        "parse.c", "prompt.c", "read.c", "refresh.c", "search.c", "sig.c",
        "term.c", "tty.c", "vi.c", "help.c", "fcns.c",
    ]
    makelist = le_dir / "makelist"
    (le_gen / "vi.h").write_text(run(["sh", str(makelist), "-h", str(le_dir / "vi.c")]).stdout)
    (le_gen / "emacs.h").write_text(run(["sh", str(makelist), "-h", str(le_dir / "emacs.c")]).stdout)
    (le_gen / "common.h").write_text(run(["sh", str(makelist), "-h", str(le_dir / "common.c")]).stdout)
    (le_gen / "fcns.h").write_text(run(["sh", str(makelist), "-fh"] + ahdr, cwd=le_gen).stdout)
    (le_gen / "fcns.c").write_text(run(["sh", str(makelist), "-fc"] + ahdr, cwd=le_gen).stdout)
    (le_gen / "help.h").write_text(run(["sh", str(makelist), "-bh"] + asrc, cwd=le_gen).stdout)
    (le_gen / "help.c").write_text(run(["sh", str(makelist), "-bc"] + asrc, cwd=le_gen).stdout)
    # Build individual C files for libedit (copying generated .c into le_gen)
    le_srcs = []
    for s in osrcs + ["tokenizer.c", "history.c"]:
        p = (le_gen / s) if (le_gen / s).exists() else (le_dir / s)
        le_srcs.append(p)
    build_static_lib(
        "edit",
        le_srcs,
        [f"-I{le_gen}", f"-I{le_dir}"],
        headers=[(le_dir / "histedit.h", "histedit.h")],
    )

    # 9. libtelnet
    ltel_dir = ROOT / "lib" / "libtelnet"
    build_static_lib(
        "telnet",
        [ltel_dir / s for s in ["auth.c", "encrypt.c", "genget.c", "getent.c", "misc.c"]],
        [f"-I{ltel_dir}", "-DENCRYPTION", "-DAUTHENTICATION", "-DHAS_CGETENT"],
    )

    # 10. liblua
    llua_dir = ROOT / "lib" / "liblua"
    llua_srcs = [
        llua_dir / s
        for s in [
            "lapi.c", "lcode.c", "lctype.c", "ldebug.c", "ldo.c", "ldump.c",
            "lfunc.c", "lgc.c", "llex.c", "lmem.c", "lobject.c", "lopcodes.c",
            "lparser.c", "lstate.c", "lstring.c", "ltable.c", "ltm.c", "lundump.c",
            "lvm.c", "lzio.c", "lauxlib.c", "lbaselib.c", "lbitlib.c", "lcorolib.c",
            "ldblib.c", "liolib.c", "lmathlib.c", "loslib.c", "lstrlib.c",
            "ltablib.c", "lutf8lib.c", "loadlib.c", "linit.c",
        ]
    ]
    build_static_lib(
        "lua",
        llua_srcs,
        [f"-I{llua_dir}", "-DLUA_COMPAT_5_2"],
        headers=[(llua_dir / h, h) for h in ["lua.h", "luaconf.h", "lualib.h", "lauxlib.h"]],
    )

    # 11. libsqlite3
    lsq_dir = ROOT / "lib" / "libsqlite3"
    build_static_lib(
        "sqlite3",
        [lsq_dir / "sqlite3.c"],
        [
            f"-I{lsq_dir}",
            '-DPACKAGE_NAME="sqlite"',
            '-DPACKAGE_VERSION="3.10.1"',
            '-DVERSION="3.10.1"',
            "-D_FILE_OFFSET_BITS=64",
            "-DHAVE_USLEEP=1",
            "-DSTDC_HEADERS=1",
            "-DHAVE_SYS_TYPES_H=1",
            "-DHAVE_SYS_STAT_H=1",
            "-DHAVE_STDLIB_H=1",
            "-DHAVE_STRING_H=1",
            "-DHAVE_STDINT_H=1",
            "-DHAVE_UNISTD_H=1",
            "-D_BSD_SOURCE=1",
            "-DSQLITE_THREADSAFE=0",
            "-DSQLITE_OMIT_LOAD_EXTENSION=1",
            "-DSQLITE_ENABLE_FTS3",
            "-DSQLITE_ENABLE_RTREE",
        ],
        headers=[(lsq_dir / "sqlite3.h", "sqlite3.h"), (lsq_dir / "sqlite3ext.h", "sqlite3ext.h")],
    )

    # 12. libkvm (using kvm_riscv.c)
    lk_dir = ROOT / "lib" / "libkvm"
    build_static_lib(
        "kvm",
        [lk_dir / s for s in ["kvm.c", "kvm_riscv.c", "kvm_file.c", "kvm_getloadavg.c", "kvm_proc.c"]],
        [f"-I{lk_dir}", f"-I{ROOT / 'sys'}", "-DLIBC_SCCS"],
    )

    # 13. Extra libc symbols needed by full userland (getloadavg, name6, getnetgrent)
    extra_libc_objs: List[Path] = []
    for extra_src in [
        ROOT / "lib" / "libc" / "gen" / "getloadavg.c",
        ROOT / "lib" / "libc" / "gen" / "getnetgrent.c",
        ROOT / "lib" / "libc" / "net" / "name6.c",
    ]:
        if extra_src.exists():
            eobj = UBUILD / "libobjs" / "libc_extra" / (extra_src.stem + ".o")
            ok, msg = compile_obj(extra_src, eobj, [])
            if ok:
                extra_libc_objs.append(eobj)
            else:
                print(f"Note: optional {extra_src.name} skipped: {msg.splitlines()[0]}")
    if extra_libc_objs:
        run([AR, "rcs", str(SYSLIB / "libc.a")] + [str(o) for o in extra_libc_objs])
        run([RANLIB, str(SYSLIB / "libc.a")])

    # 14. libresolv (libc already contains res_*, alias so -lresolv links cleanly)
    shutil.copy2(SYSLIB / "libc.a", SYSLIB / "libresolv.a")

    # 15. Optional toolchain/archive libs (libelftc, libelf, libdwarf, libarchive)
    try:
        letc_dir = ROOT / "lib" / "libelftc"
        letc_vm = parse_makefile(letc_dir / "Makefile")
        letc_srcs = [letc_dir / s for s in expand_vars(letc_vm.get("SRCS", []), letc_vm, letc_dir) if (letc_dir / s).exists()]
        if letc_srcs:
            build_static_lib("elftc", letc_srcs, [f"-I{letc_dir}", '-DGITCOUNT="0"'])
    except Exception as exc:
        print(f"Note: optional libelftc skipped: {exc}")

    try:
        lelf_dir = ROOT / "lib" / "libelf"
        lelf_gen = UBUILD / "libelf_gen"
        lelf_gen.mkdir(parents=True, exist_ok=True)
        for m4_name in ("libelf_convert", "libelf_fsize", "libelf_msize"):
            res_m4 = run(["m4", "-D", f"SRCDIR={lelf_dir}", str(lelf_dir / f"{m4_name}.m4")], cwd=lelf_dir)
            (lelf_gen / f"{m4_name}.c").write_text(res_m4.stdout)
        lelf_vm = parse_makefile(lelf_dir / "Makefile")
        lelf_srcs: List[Path] = []
        for s in expand_vars(lelf_vm.get("SRCS", []), lelf_vm, lelf_dir):
            if (lelf_gen / s).exists():
                lelf_srcs.append(lelf_gen / s)
            elif (lelf_dir / s).exists():
                lelf_srcs.append(lelf_dir / s)
        for m4_name in ("libelf_convert", "libelf_fsize", "libelf_msize"):
            if (lelf_gen / f"{m4_name}.c") not in lelf_srcs:
                lelf_srcs.append(lelf_gen / f"{m4_name}.c")
        build_static_lib("elf", lelf_srcs, [f"-I{lelf_gen}", f"-I{lelf_dir}"])
    except Exception as exc:
        print(f"Note: optional libelf skipped: {exc}")

    try:
        ldw_dir = ROOT / "lib" / "libdwarf"
        ldw_gen = UBUILD / "libdwarf_gen"
        ldw_gen.mkdir(parents=True, exist_ok=True)
        ldw_vm = parse_makefile(ldw_dir / "Makefile")
        gen_c = expand_vars(ldw_vm.get("GENSRCS", []), ldw_vm, ldw_dir)
        for gc in gen_c:
            m4p = ldw_dir / (Path(gc).stem + ".m4")
            if m4p.exists():
                res_m4 = run(["m4", "-D", f"SRCDIR={ldw_dir}", str(m4p)], cwd=ldw_dir)
                (ldw_gen / gc).write_text(res_m4.stdout)
        ldw_srcs: List[Path] = []
        for s in expand_vars(ldw_vm.get("SRCS", []), ldw_vm, ldw_dir):
            if (ldw_gen / s).exists():
                ldw_srcs.append(ldw_gen / s)
            elif (ldw_dir / s).exists():
                ldw_srcs.append(ldw_dir / s)
        build_static_lib("dwarf", ldw_srcs, [f"-I{ldw_gen}", f"-I{ldw_dir}"])
    except Exception as exc:
        print(f"Note: optional libdwarf skipped: {exc}")

    try:
        la_dir = ROOT / "lib" / "libarchive"
        la_vm = parse_makefile(la_dir / "Makefile")
        la_srcs = [la_dir / s for s in expand_vars(la_vm.get("SRCS", []), la_vm, la_dir) if (la_dir / s).exists()]
        if la_srcs:
            build_static_lib("archive", la_srcs, [f"-I{la_dir}", "-D__LIBARCHIVE_BUILD"])
    except Exception as exc:
        print(f"Note: optional libarchive skipped: {exc}")

    # 16. libmbedtls, libcrypto, libssl (Mbed TLS 3.6.3 + /dev/crypto HW ALT + OpenSSL shims)
    lmbed_cfg_dir = ROOT / "lib" / "libmbedtls"
    lmbed_dir = ROOT / "contrib" / "mbedtls"
    lmbed_inc = lmbed_dir / "include"
    lmbed_lib = lmbed_dir / "library"
    lssl_dir = ROOT / "lib" / "libssl_shim"

    mbed_hdrs: List[Tuple[Path, str]] = []
    for hp in sorted((lmbed_inc / "mbedtls").glob("*.h")):
        if hp.name != "mbedtls_config.h":
            mbed_hdrs.append((hp, f"mbedtls/{hp.name}"))
    mbed_hdrs.append((lmbed_cfg_dir / "panobsd_mbedtls_config.h", "mbedtls/mbedtls_config.h"))
    for hp in sorted((lmbed_inc / "psa").glob("*.h")):
        if hp.name != "crypto_config.h":
            mbed_hdrs.append((hp, f"psa/{hp.name}"))
    mbed_hdrs.append((lmbed_cfg_dir / "panobsd_psa_crypto_config.h", "psa/crypto_config.h"))
    for alt_h in ("aes_alt.h", "gcm_alt.h", "chacha20_alt.h"):
        mbed_hdrs.append((lmbed_cfg_dir / alt_h, alt_h))
        mbed_hdrs.append((lmbed_cfg_dir / alt_h, f"mbedtls/{alt_h}"))

    mbed_src_names = [
        "asn1parse.c", "asn1write.c", "base64.c", "bignum.c", "bignum_core.c",
        "bignum_mod.c", "bignum_mod_raw.c", "block_cipher.c", "chachapoly.c",
        "cipher.c", "cipher_wrap.c", "constant_time.c", "ecdh.c", "ecdsa.c",
        "ecp.c", "ecp_curves.c", "ecp_curves_new.c", "error.c", "hkdf.c",
        "md.c", "oid.c", "pem.c", "pk.c", "pk_ecc.c", "pk_wrap.c", "pkcs12.c",
        "pkparse.c", "platform.c", "platform_util.c", "poly1305.c",
        "psa_crypto.c", "psa_crypto_aead.c", "psa_crypto_cipher.c",
        "psa_crypto_client.c", "psa_crypto_driver_wrappers_no_static.c",
        "psa_crypto_ecp.c", "psa_crypto_ffdh.c", "psa_crypto_hash.c",
        "psa_crypto_mac.c", "psa_crypto_pake.c", "psa_crypto_rsa.c",
        "psa_crypto_slot_management.c", "psa_util.c", "rsa.c",
        "rsa_alt_helpers.c", "sha1.c", "sha256.c", "sha512.c",
        "ssl_ciphersuites.c", "ssl_client.c", "ssl_msg.c",
        "ssl_tls.c", "ssl_tls12_client.c", "ssl_tls12_server.c",
        "ssl_tls13_client.c", "ssl_tls13_generic.c", "ssl_tls13_keys.c",
        "ssl_tls13_server.c", "x509.c", "x509_crt.c",
    ]
    mbed_srcs = [lmbed_lib / s for s in mbed_src_names if (lmbed_lib / s).exists()]
    mbed_srcs.extend([lmbed_cfg_dir / "panobsd_platform.c", lmbed_cfg_dir / "panobsd_hw_alt.c"])
    build_static_lib(
        "mbedtls",
        mbed_srcs,
        [
            "-std=gnu99",
            "-DPANOBSD_DEV_CRYPTO",
            f"-I{lmbed_cfg_dir}",
            f"-I{lmbed_inc}",
            f"-I{lmbed_lib}",
            "-Wno-sign-compare",
            "-Wno-unused-function",
            "-Wno-unused-variable",
            "-Wno-maybe-uninitialized",
        ],
        headers=mbed_hdrs,
    )

    ssl_hdrs = [(hp, f"openssl/{hp.name}") for hp in sorted((lssl_dir / "include" / "openssl").glob("*.h"))]
    build_static_lib(
        "crypto",
        [lssl_dir / "bn_shim.c"],
        ["-std=gnu99", f"-I{lssl_dir / 'include'}", f"-I{lmbed_cfg_dir}"],
        headers=ssl_hdrs,
    )
    build_static_lib(
        "ssl",
        [lssl_dir / "ssl_shim.c"],
        ["-std=gnu99", f"-I{lssl_dir / 'include'}", f"-I{lmbed_cfg_dir}"],
    )

    # 17. libncurses & libpanel (ncurses 6.0)
    nc_src = ROOT / "lib" / "libncurses"
    nc_bld = UBUILD / "libncurses_build"
    if not (nc_bld / "include" / "curses.head").exists():
        if nc_bld.exists():
            shutil.rmtree(nc_bld)
        shutil.copytree(nc_src, nc_bld, symlinks=True)
    for d in ("lib", "objects"):
        (nc_bld / d).mkdir(parents=True, exist_ok=True)
    nc_cflags = " ".join(UCFLAGS + ["-Wno-sign-compare", "-Wno-maybe-uninitialized", "-Wno-attributes"])
    nc_build_cppflags = "-DHAVE_CONFIG_H -DUSE_BUILD_CC -I../ncurses -I. -I../include"
    nc_target_cppflags = "-DHAVE_CONFIG_H -I. -I../include -I../ncurses -DNDEBUG"
    run(["make", "-C", str(nc_bld / "include"), "all"])
    nc_mk_args = [
        f"-j{MAX_WORKERS}",
        f"CC={CC}",
        f"CPP={CC} -E",
        f"AR={AR}",
        "ARFLAGS=rcs",
        f"RANLIB={RANLIB}",
        "BUILD_CC=gcc",
        f"BUILD_CPPFLAGS={nc_build_cppflags}",
        "BUILD_CCFLAGS=-O2",
        f"CPPFLAGS={nc_target_cppflags}",
        f"CFLAGS={nc_cflags}",
    ]
    run(["make", "-C", str(nc_bld / "ncurses")] + nc_mk_args + ["../lib/libncurses.a"])
    run(["make", "-C", str(nc_bld / "panel")] + nc_mk_args + ["../lib/libpanel.a"])
    shutil.copy2(nc_bld / "lib" / "libncurses.a", SYSLIB / "libncurses.a")
    shutil.copy2(nc_bld / "lib" / "libncurses.a", SYSLIB / "libtinfo.a")
    shutil.copy2(nc_bld / "lib" / "libpanel.a", SYSLIB / "libpanel.a")
    run([RANLIB, str(SYSLIB / "libncurses.a")])
    run([RANLIB, str(SYSLIB / "libtinfo.a")])
    run([RANLIB, str(SYSLIB / "libpanel.a")])
    (SYSINC / "ncurses").mkdir(parents=True, exist_ok=True)
    shutil.copy2(nc_bld / "include" / "curses.h", SYSINC / "ncurses.h")
    shutil.copy2(nc_bld / "include" / "curses.h", SYSINC / "ncurses" / "curses.h")
    shutil.copy2(nc_bld / "include" / "curses.h", SYSINC / "ncurses" / "ncurses.h")
    for hname in ("term.h", "unctrl.h", "ncurses_dll.h", "panel.h", "term_entry.h", "tic.h", "termcap.h"):
        hp = nc_bld / "include" / hname
        if not hp.exists() and (nc_bld / "panel" / hname).exists():
            hp = nc_bld / "panel" / hname
        if hp.exists():
            shutil.copy2(hp, SYSINC / hname)
            shutil.copy2(hp, SYSINC / "ncurses" / hname)
    print("Built libncurses.a & libpanel.a (ncurses 6.0)")


def eval_mk_cond(expr: str) -> bool:
    s = re.sub(r"\s+", " ", expr.strip())
    while len(s) >= 2 and s[0] == "(" and s[-1] == ")":
        s = s[1:-1].strip()
    m = re.match(r'^\$\{MACHINE\}\s*==\s*"([^"]+)"$', s)
    if m:
        return m.group(1) == "riscv"
    if re.match(r'^\$\{HOSTPROG(?::U)?\}\s*==\s*""$', s):
        return True
    return False


def parse_makefile(mk_path: Path) -> Dict[str, object]:
    raw = mk_path.read_text(errors="replace")
    # Join backslash continuations
    lines: List[str] = []
    cur = ""
    for line in raw.splitlines():
        s = line.rstrip()
        if s.endswith("\\"):
            cur += s[:-1] + " "
        else:
            cur += s
            lines.append(cur)
            cur = ""
    if cur:
        lines.append(cur)

    vars_map: Dict[str, List[str]] = {}
    # Stack frames: [parent_active, branch_taken, cur_active]
    cond_stack: List[List[bool]] = []
    for line in lines:
        st = line.strip()
        if not st or st.startswith("#"):
            continue
        if st.startswith(".ifdef") or st.startswith(".ifndef"):
            parent = all(f[2] for f in cond_stack)
            cond_stack.append([parent, False, False])
            continue
        if st.startswith(".if"):
            parent = all(f[2] for f in cond_stack)
            cur_act = parent and eval_mk_cond(st[3:])
            cond_stack.append([parent, cur_act, cur_act])
            continue
        if st.startswith(".elif"):
            if cond_stack:
                frame = cond_stack[-1]
                cur_act = frame[0] and (not frame[1]) and eval_mk_cond(st[5:])
                frame[2] = cur_act
                if cur_act:
                    frame[1] = True
            continue
        if st.startswith(".else"):
            if cond_stack:
                frame = cond_stack[-1]
                cur_act = frame[0] and (not frame[1])
                frame[2] = cur_act
                if cur_act:
                    frame[1] = True
            continue
        if st.startswith(".endif"):
            if cond_stack:
                cond_stack.pop()
            continue
        if cond_stack and not cond_stack[-1][2]:
            continue
        mp = re.match(r"^\.PATH\s*:\s*(.*)$", st)
        if mp:
            val = re.sub(r"\s+#.*$", "", mp.group(1))
            vars_map.setdefault(".PATH", []).extend(val.split())
            continue
        m = re.match(r"^([A-Za-z0-9_.]+)\s*(\+?=|\?=|:=|=)\s*(.*)$", st)
        if not m:
            continue
        key, op, val = m.group(1), m.group(2), m.group(3)
        if "#" in val:
            # strip make inline comments outside quotes naively when preceded by whitespace
            val = re.sub(r"\s+#.*$", "", val)
        try:
            toks = shlex.split(val)
        except ValueError:
            toks = val.split()
        if op == "=" or op == ":=":
            vars_map[key] = toks
        elif op == "?=":
            if key not in vars_map:
                vars_map[key] = toks
        elif op == "+=":
            vars_map.setdefault(key, []).extend(toks)
    return vars_map


def expand_vars(toks: List[str], vars_map: Dict[str, List[str]], curdir: Path) -> List[str]:
    out: List[str] = []
    for t in toks:
        for _ in range(3):
            nxt = t.replace("${.CURDIR}", str(curdir)).replace("$(.CURDIR)", str(curdir))
            nxt = re.sub(r"\$\{([A-Za-z0-9_]+)\}|\$\(([A-Za-z0-9_]+)\)", lambda m: " ".join(vars_map.get(m.group(1) or m.group(2), [])), nxt)
            if nxt == t:
                break
            t = nxt
        t = t.replace("-I/sys", f"-I{ROOT / 'sys'}")
        if t.startswith("-I") and len(t) > 2:
            incp = Path(t[2:])
            if not incp.is_absolute():
                t = f"-I{(curdir / incp).resolve()}"
            out.append(t)
            continue
        if " " in t and (t.startswith("-D") or t.startswith("-U")):
            out.append(t)
            continue
        try:
            subs = shlex.split(t)
        except ValueError:
            subs = t.split()
        for sub in subs:
            if not sub or "${" in sub or "$(" in sub:
                continue
            out.append(sub)
    return out


def discover_subdirs(cat: str) -> List[Tuple[str, Path]]:
    cat_dir = ROOT / cat
    mk = cat_dir / "Makefile"
    if not mk.exists():
        return []
    vm = parse_makefile(mk)
    subdirs = vm.get("SUBDIR", []) + EXTRA_SUBDIRS.get((cat, None), [])
    result: List[Tuple[str, Path]] = []
    seen: Set[str] = set()
    for sd in subdirs:
        if sd in seen:
            continue
        seen.add(sd)
        if (cat, sd) in SKIP_DIRS:
            continue
        p = cat_dir / sd
        if (p / "Makefile").exists():
            result.append((sd, p))
    return result


def prepare_special(cat: str, sd: str, src_dir: Path, work_dir: Path) -> Optional[Tuple[str, List[Path], List[str], List[str], List[str]]]:
    work_dir.mkdir(parents=True, exist_ok=True)
    # Custom recipes for multi-step Makefiles
    if (cat, sd) == ("bin", "csh"):
        err_h = (work_dir / "error.h")
        err_lines = ["/* generated */", "#ifndef _h_sh_err", "#define _h_sh_err"]
        for line in (src_dir / "error.c").read_text(errors="replace").splitlines():
            if line.startswith("#define") and "ERR_" in line:
                err_lines.append(line)
        err_lines.append("#endif /* _h_sh_err */")
        err_h.write_text("\n".join(err_lines) + "\n")
        (work_dir / "const.h").write_text("/* placeholder */\n")
        # Build const.h using preprocessor + regex
        res = run(
            [CC, "-E"] + UCFLAGS + [f"-I{src_dir}", f"-I{work_dir}", "-DBUILTIN", "-DFILEC", "-UNLS", "-DNLS=0", "-DSHORT_STRINGS", str(src_dir / "const.c")],
            check=False,
        )
        const_names = sorted(set(re.findall(r"(?:\bChar|\bshort)\s+(STR[A-Za-z0-9_]*)\s*\[", res.stdout)))
        (work_dir / "const.h").write_text(
            "/* generated */\n" + "\n".join(f"extern Char {n}[];" for n in const_names) + "\n"
        )
        srcs = [
            src_dir / s
            for s in [
                "alloc.c", "char.c", "const.c", "csh.c", "dir.c", "dol.c", "error.c",
                "exec.c", "exp.c", "file.c", "func.c", "glob.c", "hist.c", "init.c",
                "lex.c", "misc.c", "parse.c", "proc.c", "sem.c", "set.c", "str.c", "time.c",
            ]
        ]
        return ("csh", srcs, [f"-I{work_dir}", f"-I{src_dir}", "-DBUILTIN", "-DFILEC", "-DNLS", "-DSHORT_STRINGS"], [], [])

    if (cat, sd) == ("bin", "ksh"):
        res = run(["sh", str(src_dir / "emacs-gen.sh"), str(src_dir / "emacs.c")])
        (work_dir / "emacs.out").write_text(res.stdout)
        srcs = [
            src_dir / s
            for s in [
                "alloc.c", "c_ksh.c", "c_sh.c", "c_test.c", "c_ulimit.c", "edit.c",
                "emacs.c", "eval.c", "exec.c", "expr.c", "history.c", "io.c", "jobs.c",
                "lex.c", "mail.c", "main.c", "misc.c", "path.c", "shf.c", "syn.c",
                "table.c", "trap.c", "tree.c", "tty.c", "var.c", "version.c", "vi.c",
            ]
        ]
        return ("ksh", srcs, [f"-I{work_dir}", f"-I{src_dir}"], [], [])

    if (cat, sd) == ("usr.bin", "awk"):
        run(["byacc", "-d", str(src_dir / "awkgram.y")], cwd=work_dir)
        (work_dir / "y.tab.c").rename(work_dir / "ytab.c")
        (work_dir / "y.tab.h").rename(work_dir / "ytab.h")
        run(["gcc", f"-I{work_dir}", "-DNDEBUG", str(src_dir / "maketab.c"), "-o", str(work_dir / "maketab")])
        pt = run([str(work_dir / "maketab")], cwd=work_dir)
        (work_dir / "proctab.c").write_text(pt.stdout)
        srcs = [
            work_dir / "ytab.c",
            src_dir / "lex.c",
            src_dir / "b.c",
            src_dir / "main.c",
            src_dir / "parse.c",
            src_dir / "lib.c",
            src_dir / "run.c",
            src_dir / "tran.c",
            work_dir / "proctab.c",
        ]
        return ("awk", srcs, [f"-I{work_dir}", f"-I{src_dir}", "-DNDEBUG"], ["-lm"], [])

    if (cat, sd) == ("usr.bin", "vi/common"):
        (work_dir / "compat.h").write_text("")
        excmd = (src_dir.parent / "ex" / "excmd.h.stub").read_text()
        excmd += run(["awk", "-f", str(src_dir.parent / "ex" / "excmd.awk"), str(src_dir.parent / "ex" / "excmd.c")]).stdout
        (work_dir / "excmd.h").write_text(excmd)
        opts = (src_dir / "options.h.stub").read_text()
        opts += run(["awk", "-f", str(src_dir / "options.awk"), str(src_dir / "options.c")]).stdout
        (work_dir / "options.h").write_text(opts)
        vm = parse_makefile(src_dir / "Makefile")
        search_dirs = [src_dir.parent / d for d in ["common", "ex", "sex", "vi", "svi", "xaw"]]
        srcs: List[Path] = []
        for s in expand_vars(vm.get("SRCS", []), vm, src_dir):
            for d in search_dirs:
                if (d / s).exists():
                    srcs.append(d / s)
                    break
        cflags = [f"-I{work_dir}", "-DOLD_CURSES"] + [f"-I{d}" for d in search_dirs]
        return ("nvi", srcs, cflags, ["-locurses", "-ltermlib"], ["vi", "ex", "view"])

    if (cat, sd) == ("usr.bin", "bc"):
        run(["byacc", "-d", str(src_dir / "bc.y")], cwd=work_dir)
        (work_dir / "y.tab.c").rename(work_dir / "bc.c")
        run(["flex", "-o", str(work_dir / "scan.c"), str(src_dir / "scan.l")])
        srcs = [work_dir / "bc.c", work_dir / "scan.c"]
        return ("bc", srcs, [f"-I{work_dir}", f"-I{src_dir}"], ["-ledit", "-ltermcap", "-ll"], [])

    if (cat, sd) == ("usr.bin", "kdump"):
        ioctl_lines = [
            "#include <sys/param.h>",
            "#include <sys/socket.h>",
            "#include <sys/socketvar.h>",
            "#include <net/route.h>",
            "#include <net/if.h>",
            "#include <sys/termios.h>",
            "#define COMPAT_43",
            "#include <sys/ioctl.h>",
            "",
            "char *ioctlname(int val) {",
        ]
        seen_ioctls: Set[str] = set()
        for hdr in ("ioctl.h", "ttycom.h", "filio.h", "sockio.h"):
            hp = ROOT / "sys" / "sys" / hdr
            if not hp.exists():
                continue
            for line in hp.read_text(errors="replace").splitlines():
                m = re.match(r"^\s*#\s*define\s+((?:TIO|FIO|SIO|OSIO)[A-Z0-9_]*)\s+_IO", line)
                if m and m.group(1) not in seen_ioctls:
                    name = m.group(1)
                    seen_ioctls.add(name)
                    ioctl_lines.append(f'\tif (val == {name}) return ("{name}");')
        ioctl_lines.append("\treturn (NULL);")
        ioctl_lines.append("}")
        (work_dir / "ioctl.c").write_text("\n".join(ioctl_lines) + "\n")
        ktrace_dir = src_dir.parent / "ktrace"
        return ("kdump", [src_dir / "kdump.c", work_dir / "ioctl.c", ktrace_dir / "subr.c"], [f"-I{src_dir}", f"-I{ktrace_dir}", f"-I{work_dir}"], [], [])

    return None


def resolve_yacc_lex(src_dir: Path, work_dir: Path, src_names: List[str], search_dirs: List[Path]) -> List[Path]:
    srcs: List[Path] = []
    # Also detect .y or .l paired with .c in SRCS (e.g. ftpcmd.c <- ftpcmd.y)
    for s in src_names:
        if s.endswith(".y"):
            yp = next((d / s for d in search_dirs if (d / s).exists()), None)
            if yp:
                work_dir.mkdir(parents=True, exist_ok=True)
                run(["byacc", "-d", str(yp)], cwd=work_dir)
                out_c = work_dir / (Path(s).stem + ".c")
                (work_dir / "y.tab.c").rename(out_c)
                srcs.append(out_c)
                continue
        if s.endswith(".l"):
            lp = next((d / s for d in search_dirs if (d / s).exists()), None)
            if lp:
                work_dir.mkdir(parents=True, exist_ok=True)
                out_c = work_dir / (Path(s).stem + ".c")
                run(["flex", "-o", str(out_c), str(lp)])
                srcs.append(out_c)
                continue
        found = next((d / s for d in search_dirs if (d / s).exists()), None)
        if not found and s.endswith(".c"):
            yp = next((d / (Path(s).stem + ".y") for d in search_dirs if (d / (Path(s).stem + ".y")).exists()), None)
            if yp:
                work_dir.mkdir(parents=True, exist_ok=True)
                run(["byacc", "-d", str(yp)], cwd=work_dir)
                out_c = work_dir / s
                (work_dir / "y.tab.c").rename(out_c)
                srcs.append(out_c)
                continue
            lp = next((d / (Path(s).stem + ".l") for d in search_dirs if (d / (Path(s).stem + ".l")).exists()), None)
            if lp:
                work_dir.mkdir(parents=True, exist_ok=True)
                out_c = work_dir / s
                run(["flex", "-o", str(out_c), str(lp)])
                srcs.append(out_c)
                continue
        if found:
            srcs.append(found)
    return srcs


def build_one_prog(cat: str, sd: str, src_dir: Path) -> Tuple[str, bool, str, List[Tuple[str, str]]]:
    work_dir = UBUILD / "progs" / cat / sd.replace("/", "_")
    special = prepare_special(cat, sd, src_dir, work_dir)
    if special is not None:
        prog, srcs, extra_cflags, ldadd, link_aliases = special
    else:
        vm = parse_makefile(src_dir / "Makefile")
        progs = expand_vars(vm.get("PROG", []), vm, src_dir)
        if not progs:
            return (f"{cat}/{sd}", True, "skipped (no PROG)", [])
        prog = progs[0]
        path_toks = expand_vars(vm.get(".PATH", []), vm, src_dir)
        search_dirs = [src_dir] + [
            (Path(p) if Path(p).is_absolute() else (src_dir / p).resolve())
            for p in path_toks
        ]
        cflags_raw = expand_vars(vm.get("CFLAGS", []) + vm.get("DEFS", []) + vm.get("DFLAGS", []), vm, src_dir)
        extra_cflags = [f"-I{work_dir}", f"-I{src_dir}"] + [
            c for c in cflags_raw if not c.startswith("-g") and not c.startswith("-W")
        ]
        if (cat, sd) == ("usr.bin", "whatis") and (src_dir.parent / "man") not in search_dirs:
            search_dirs.append(src_dir.parent / "man")
        if cat == "sbin" and sd.startswith("mount_") and (ROOT / "sbin" / "mount") not in search_dirs:
            search_dirs.append(ROOT / "sbin" / "mount")
        # Clean -I paths from .PATH
        for sd_p in search_dirs[1:]:
            extra_cflags.append(f"-I{sd_p}")
        ldadd = [x for x in expand_vars(vm.get("LDADD", []), vm, src_dir) if x.startswith("-l") or x.startswith("-L")]
        # Normalize -l flags
        norm_ldadd: List[str] = []
        for x in ldadd:
            if x == "-ltermlib":
                norm_ldadd.append("-ltermcap")
            elif x == "-lcurses":
                norm_ldadd.append("-locurses")
            elif x == "-lfl":
                norm_ldadd.append("-ll")
            elif x in ("-lutil", "-lc"):
                continue
            else:
                norm_ldadd.append(x)
        if "-lssl" in norm_ldadd and "-lcrypto" not in norm_ldadd:
            norm_ldadd.append("-lcrypto")
        if ("-lssl" in norm_ldadd or "-lcrypto" in norm_ldadd) and "-lmbedtls" not in norm_ldadd:
            norm_ldadd.append("-lmbedtls")
        if "-lncurses" in norm_ldadd or "-lpanel" in norm_ldadd:
            extra_cflags.insert(0, f"-I{SYSINC / 'ncurses'}")
        ldadd = norm_ldadd

        raw_srcs = expand_vars(vm.get("SRCS", []), vm, src_dir)
        if not raw_srcs:
            # Default BSD <bsd.prog.mk> source is ${PROG}.c
            raw_srcs = [f"{prog}.c"]
        raw_stems = {Path(s).stem for s in raw_srcs}
        for ob in expand_vars(vm.get("OBJS", []), vm, src_dir):
            if ob.endswith(".o"):
                stem = Path(ob).stem
                if stem not in raw_stems:
                    for ext in (".y", ".l", ".c"):
                        if any((d / f"{stem}{ext}").exists() for d in search_dirs):
                            raw_srcs.append(f"{stem}{ext}")
                            raw_stems.add(stem)
                            break
        srcs = resolve_yacc_lex(src_dir, work_dir, raw_srcs, search_dirs)
        if not srcs:
            return (f"{cat}/{sd}", False, "no sources found", [])

        link_aliases = []
        links_toks = expand_vars(vm.get("LINKS", []), vm, src_dir)
        # LINKS comes in pairs: src dst src dst ...
        for idx in range(0, len(links_toks) - 1, 2):
            dst_name = Path(links_toks[idx + 1]).name
            if dst_name and dst_name != prog:
                link_aliases.append(dst_name)

    dest_sub = {
        "bin": "bin",
        "sbin": "sbin",
        "usr.bin": "usr/bin",
        "usr.sbin": "usr/sbin",
        "libexec": "usr/libexec",
        "games": "usr/games",
    }[cat]
    vfs_path = f"/{dest_sub}/{prog}"
    out_bin = ROOTFS_FULL / dest_sub / prog
    out_bin.parent.mkdir(parents=True, exist_ok=True)

    links_to_make = [(vfs_path, f"/{dest_sub}/{a}") for a in link_aliases]

    if vfs_path in PROTECTED_BINS and out_bin.exists():
        # Still record links for protected binaries like /bin/test -> /bin/[ or /sbin/reboot -> /sbin/halt
        return (vfs_path, True, "protected core kept", links_to_make)

    work_dir.mkdir(parents=True, exist_ok=True)
    objs: List[Path] = []
    for idx, src in enumerate(srcs):
        obj = work_dir / f"{idx}_{src.stem}.o"
        ok, msg = compile_obj(src, obj, extra_cflags)
        if not ok:
            return (vfs_path, False, msg, [])
        objs.append(obj)

    elf = work_dir / f"{prog}.elf"
    link_cmd = (
        [CC]
        + ULDFLAGS
        + ["-o", str(elf), str(SYSLIB / "crt0.o")]
        + [str(o) for o in objs]
        + ldadd
        + ["-lutil", "-lc", "-lgcc"]
    )
    res = subprocess.run(link_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if res.returncode != 0:
        return (vfs_path, False, f"link: {res.stdout}", [])

    run([STRIP, "-s", "-o", str(out_bin), str(elf)])
    os.chmod(out_bin, 0o755)
    return (vfs_path, True, "built", links_to_make)


def seed_rootfs_full() -> None:
    if ROOTFS_FULL.exists():
        shutil.rmtree(ROOTFS_FULL)
    shutil.copytree(ROOTFS_CORE, ROOTFS_FULL, symlinks=True)

    for rel in [
        "bin", "sbin", "usr/bin", "usr/sbin", "usr/libexec", "usr/games",
        "usr/local/bin", "usr/local/sbin", "usr/local/man/man1",
        "usr/local/man/man5", "usr/local/man/man8", "usr/local/share",
        "usr/share/misc", "usr/share/terminfo", "etc", "etc/defaults",
        "etc/rc.d", "etc/ssl", "etc/opkg", "dev", "var/run", "var/log",
        "var/cache/opkg", "var/lib/opkg/lists", "var/lib/opkg/info",
        "mnt", "home",
    ]:
        (ROOTFS_FULL / rel).mkdir(parents=True, exist_ok=True)
    tmp_dir = ROOTFS_FULL / "tmp"
    tmp_dir.mkdir(parents=True, exist_ok=True)
    os.chmod(tmp_dir, 0o1777)

    for rel_file in ("var/run/utmp", "var/log/wtmp", "var/lib/opkg/status"):
        fp = ROOTFS_FULL / rel_file
        fp.write_bytes(b"")
        os.chmod(fp, 0o644)

    etc_src_root = ROOT / "userland" / "etc"
    for cur, _, files in os.walk(etc_src_root):
        cur_p = Path(cur)
        rel_sub = cur_p.relative_to(etc_src_root)
        dst_dir = ROOTFS_FULL / "etc" / rel_sub
        dst_dir.mkdir(parents=True, exist_ok=True)
        for fn in files:
            if rel_sub == Path(".") and fn == "rc.conf.ramdisk":
                continue
            src = cur_p / fn
            dst = dst_dir / fn
            shutil.copy2(src, dst)
            is_exec = fn in ("rc", "rc.shutdown") or (rel_sub == Path("rc.d") and fn.endswith(".sh"))
            os.chmod(dst, 0o755 if is_exec else 0o644)

    shutil.copy2(ROOT / "userland" / "etc" / "termcap", ROOTFS_FULL / "usr" / "share" / "misc" / "termcap")
    more_help = ROOT / "usr.bin" / "more" / "more.help"
    if more_help.exists():
        shutil.copy2(more_help, ROOTFS_FULL / "usr" / "share" / "misc" / "more.help")

    opkg_dir = ROOT / "contrib" / "opkg"
    for cfg in ("options.conf", "sources.conf"):
        dst_cfg = ROOTFS_FULL / "etc" / "opkg" / cfg
        shutil.copy2(opkg_dir / cfg, dst_cfg)
        os.chmod(dst_cfg, 0o644)

    terminfo_src = ROOT / "lib" / "libncurses" / "misc" / "terminfo.src"
    terminfo_dst = ROOTFS_FULL / "usr" / "share" / "terminfo"
    run([
        "tic", "-x",
        "-e", "vt100,vt102,vt220,xterm,xterm-color,xterm-256color,ansi,dumb,screen,linux,cons25",
        "-o", str(terminfo_dst),
        str(terminfo_src),
    ])

    vmunix_strip = BUILD / "vmunix.strip"
    if vmunix_strip.exists():
        vmunix_dst = ROOTFS_FULL / "vmunix"
        shutil.copy2(vmunix_strip, vmunix_dst)
        os.chmod(vmunix_dst, 0o755)


def build_opkg() -> None:
    """Build native /usr/bin/opkg from contrib/opkg into ROOTFS_FULL."""
    opkg_dir = ROOT / "contrib" / "opkg"
    opkg_work = UBUILD / "progs" / "contrib" / "opkg"
    opkg_work.mkdir(parents=True, exist_ok=True)
    vm = parse_makefile(opkg_dir / "Makefile")
    raw_srcs = expand_vars(vm.get("SRCS", []), vm, opkg_dir)
    extra_cflags = [
        "-std=gnu99",
        f"-I{opkg_dir}",
        f"-I{ROOT / 'lib' / 'libarchive'}",
        '-DHOST_CPU_STR="riscv32"',
        '-DDATADIR="/usr/lib"',
        '-DVERSION="0.3.2-PanoBSD"',
        "-DHAVE_SOLVER_INTERNAL",
        "-Wno-sign-compare",
        "-Wno-maybe-uninitialized",
    ]
    objs: List[Path] = []
    tasks = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=MAX_WORKERS) as ex:
        for idx, s in enumerate(raw_srcs):
            src = opkg_dir / s
            obj = opkg_work / f"{idx}_{src.stem}.o"
            objs.append(obj)
            tasks.append(ex.submit(compile_obj, src, obj, extra_cflags))
        for fut in concurrent.futures.as_completed(tasks):
            ok, msg = fut.result()
            if not ok:
                raise RuntimeError(f"opkg failed:\n{msg}")

    elf = opkg_work / "opkg.elf"
    out_bin = ROOTFS_FULL / "usr" / "bin" / "opkg"
    out_bin.parent.mkdir(parents=True, exist_ok=True)
    link_cmd = (
        [CC]
        + ULDFLAGS
        + ["-o", str(elf), str(SYSLIB / "crt0.o")]
        + [str(o) for o in objs]
        + ["-larchive", "-lz", "-lutil", "-lc", "-lgcc"]
    )
    res = subprocess.run(link_cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"opkg link failed:\n{res.stdout}")
    run([STRIP, "-s", "-o", str(out_bin), str(elf)])
    os.chmod(out_bin, 0o755)
    print(f"Built /usr/bin/opkg ({len(objs)} objs, {out_bin.stat().st_size // 1024} KB)")


def generate_makedev(dev_lines: List[str], out_path: Path) -> None:
    nodes: List[Tuple[str, str, str, str, str]] = []
    cur_kind = ""
    cur_name = ""
    cur_attrs: Dict[str, str] = {}

    def flush_node() -> None:
        if cur_kind and cur_name:
            dtype = "b" if cur_kind == "bdev" else "c"
            nodes.append((
                cur_name,
                dtype,
                cur_attrs.get("major", "0"),
                cur_attrs.get("minor", "0"),
                cur_attrs.get("mode", "0644"),
            ))

    for raw in dev_lines:
        st = raw.strip()
        if not st:
            continue
        parts = st.split(None, 1)
        kw = parts[0]
        val = parts[1] if len(parts) > 1 else ""
        if kw in ("bdev", "cdev"):
            flush_node()
            cur_kind = kw
            cur_name = val[5:] if val.startswith("/dev/") else val.lstrip("/")
            cur_attrs = {}
        elif kw in ("mode", "major", "minor"):
            cur_attrs[kw] = val
    flush_node()

    script_lines = [
        "#!/bin/sh",
        "# SPDX-License-Identifier: GPL-3.0-or-later",
        "# Auto-generated PanoBSD /dev/MAKEDEV (POSIX sh; works on PanoBSD and Linux NFS servers)",
        'PATH="/sbin:/bin:/usr/sbin:/usr/bin:$PATH"',
        "export PATH",
        'DEVDIR="${1:-.}"',
        'cd "$DEVDIR" || exit 1',
        "mkdev() {",
        '    if [ ! -c "$1" ] && [ ! -b "$1" ]; then',
        '        rm -f "$1"',
        '        mknod "$1" "$2" "$3" "$4" || return 1',
        "    fi",
        '    chmod "$5" "$1"',
        "}",
    ]
    for name, dtype, major, minor, mode in nodes:
        script_lines.append(f"mkdev {name} {dtype} {major} {minor} {mode}")
    script_lines.append("")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(script_lines))
    os.chmod(out_path, 0o755)


def generate_manifest(out_manifest: Path) -> None:
    dev_lines: List[str] = []
    for line in (ROOT / "userland" / "ramdisk.manifest").read_text().splitlines():
        st = line.strip()
        if st.startswith("bdev ") or st.startswith("cdev "):
            dev_lines.append(line)
        elif dev_lines and (st.startswith("mode ") or st.startswith("major ") or st.startswith("minor ")):
            dev_lines.append(line)

    generate_makedev(dev_lines, ROOTFS_FULL / "dev" / "MAKEDEV")

    lines: List[str] = [
        "# Auto-generated full userland FFS manifest",
        "",
        "default",
        "owner 0",
        "group 0",
        "dirmode 0755",
        "filemode 0644",
        "",
    ]

    seen_inodes: Dict[Tuple[int, int], str] = {}
    for cur, dirs, files in os.walk(ROOTFS_FULL):
        dirs.sort()
        files.sort()
        cur_p = Path(cur)
        rel_dir = cur_p.relative_to(ROOTFS_FULL)
        if str(rel_dir) != ".":
            vfs_dir = "/" + rel_dir.as_posix()
            mode = 0o1777 if vfs_dir == "/tmp" else 0o755
            lines.append(f"dir {vfs_dir}")
            lines.append(f"mode 0{mode:03o}")
        for fn in files:
            fp = cur_p / fn
            st = os.lstat(fp)
            vfs_file = "/" + fp.relative_to(ROOTFS_FULL).as_posix()
            if os.path.islink(fp):
                lines.append(f"symlink {vfs_file}")
                lines.append(f"target {os.readlink(fp)}")
                lines.append("mode 0777")
            else:
                key = (st.st_dev, st.st_ino)
                if key in seen_inodes:
                    lines.append(f"link {vfs_file}")
                    lines.append(f"target {seen_inodes[key]}")
                else:
                    seen_inodes[key] = vfs_file
                    fmode = ((st.st_mode & 0o6000) | 0o755) if (st.st_mode & 0o111) else 0o644
                    lines.append(f"file {vfs_file}")
                    lines.append(f"mode 0{fmode:03o}")

    lines.append("")
    lines.extend(dev_lines)
    lines.append("")
    out_manifest.write_text("\n".join(lines))


def main() -> int:
    UBUILD.mkdir(parents=True, exist_ok=True)
    print("=== Step 1/4: Building RV32 userland libraries ===")
    build_all_libs()

    print("=== Step 2/4: Seeding build/rootfs_full ===")
    seed_rootfs_full()

    print("=== Step 3/4: Building all available userland programs ===")
    jobs: List[Tuple[str, str, Path]] = []
    for cat in ("bin", "sbin", "usr.bin", "usr.sbin", "libexec", "games"):
        for sd, p in discover_subdirs(cat):
            jobs.append((cat, sd, p))

    built: List[str] = []
    kept: List[str] = []
    skipped: List[str] = []
    failures: List[Tuple[str, str]] = []
    pending_links: List[Tuple[str, str]] = []

    with concurrent.futures.ThreadPoolExecutor(max_workers=MAX_WORKERS) as ex:
        futs = [ex.submit(build_one_prog, c, sd, p) for c, sd, p in jobs]
        for fut in concurrent.futures.as_completed(futs):
            vpath, ok, note, links = fut.result()
            pending_links.extend(links)
            if ok:
                if note == "built":
                    built.append(vpath)
                elif note == "protected core kept":
                    kept.append(vpath)
                else:
                    skipped.append(f"{vpath} ({note})")
            else:
                failures.append((vpath, note))

    links_created = 0
    for src_vfs, dst_vfs in sorted(set(pending_links)):
        src_fp = ROOTFS_FULL / src_vfs.lstrip("/")
        dst_fp = ROOTFS_FULL / dst_vfs.lstrip("/")
        if src_fp.exists():
            dst_fp.parent.mkdir(parents=True, exist_ok=True)
            if dst_fp.exists():
                dst_fp.unlink()
            os.link(src_fp, dst_fp)
            links_created += 1

    fail_log = UBUILD / "failures.log"
    fail_text = []
    for vp, msg in sorted(failures):
        fail_text.append(f"=== {vp} ===\n{msg.strip()}\n")
    fail_log.write_text("\n".join(fail_text))

    print("=== Building /usr/bin/opkg ===")
    build_opkg()
    built.append("/usr/bin/opkg")

    print("=== Building X11R6 + XRandR (Xfbdev, libX11, twm, xterm, xrandr, xsetroot, xclock, xinit) ===")
    subprocess.run(
        [
            "make",
            "-C",
            str(ROOT),
            "-f",
            "x11/x11.mk",
            f"TOPDIR={ROOT}",
            f"ROOTFS_FULL={ROOTFS_FULL}",
            f"XBUILD={BUILD / 'x11'}",
            "x11-rv32",
        ],
        check=True,
    )

    print("=== Step 4/4: Generating rootfs_full.manifest ===")
    manifest_out = BUILD / "rootfs_full.manifest"
    generate_manifest(manifest_out)

    total_bytes = sum(
        (Path(dp) / f).stat().st_size
        for dp, _, fs in os.walk(ROOTFS_FULL)
        for f in fs
        if not (Path(dp) / f).is_symlink()
    )
    print(
        f"Summary: built={len(built)}, core_kept={len(kept)}, links={links_created}, "
        f"skipped={len(skipped)}, failed={len(failures)}, size={total_bytes // 1024} KB"
    )
    print(f"Failure details written to {fail_log}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
