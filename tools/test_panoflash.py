#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Unit & Mock-Server Tests for tools/panoflash.py (UDP :5054 + Factory TNP)."""

import argparse
import pathlib
import socket
import struct
import sys
import tempfile
import threading
import unittest
import zlib

TOOLS_DIR = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS_DIR))
import panoflash as pf  # noqa: E402


def make_dummy_gateware(size: int = 256) -> bytes:
    buf = bytearray(b"\xFF" * size)
    buf[16:20] = b"\xAA\x99\x55\x66"
    return bytes(buf)


def make_dummy_ptfw(raw_len: int = 128) -> bytes:
    raw = bytes((i & 0xFF) for i in range(raw_len))
    pay_crc = zlib.crc32(raw) & 0xFFFFFFFF
    load = 0x40000000
    head_wo_crc = struct.pack("<IHHIIIII", pf.PTFW_MAGIC, 1, 0, raw_len, raw_len, load, load, pay_crc)
    hdr_crc = zlib.crc32(head_wo_crc) & 0xFFFFFFFF
    return head_wo_crc + struct.pack("<I", hdr_crc) + raw


class MockPanoVncUdpServer(threading.Thread):
    def __init__(self, sys_id: int = pf.SYS_ID_G2, flash_size: int = 0x980000):
        super().__init__(daemon=True)
        self.sys_id = sys_id
        self.flash = bytearray(b"\xFF" * flash_size)
        self.flash[0:16] = b"GOLDEN_PROTECTED"
        self.mac = bytes.fromhex("025056000201")
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.running = True
        self.stage = bytearray()
        self.stage_off = 0
        self.stage_len = 0

    def run(self) -> None:
        self.sock.settimeout(0.05)
        while self.running:
            try:
                data, addr = self.sock.recvfrom(2048)
            except socket.timeout:
                continue
            except OSError:
                break
            if len(data) < pf.PV_HDR_SIZE or data[:2] != b"PT":
                continue
            _, cmd, _, seq, arg0, arg1 = struct.unpack(pf.PV_HDR_FMT, data[:pf.PV_HDR_SIZE])
            pay = data[pf.PV_HDR_SIZE:]
            if cmd == pf.PV_CMD_DISCOVER:
                info = self.mac + struct.pack("<BBIIIIII", 4, 1, 0xC000020A, 0xFFFFFF00, 0xC0000201, 1000, 5, 6)
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, 0, seq, self.sys_id, 0x012018) + info, addr)
            elif cmd == pf.PV_CMD_FLASH_READ:
                chunk = bytes(self.flash[arg0:arg0 + arg1])
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, 0, seq, arg0, len(chunk)) + chunk, addr)
            elif cmd == pf.PV_CMD_FLASH_BEG:
                try:
                    pf.validate_protected_write(pf.board_from_sys_id(self.sys_id), arg0, arg1)
                    self.stage = bytearray(arg1)
                    self.stage_off = arg0
                    self.stage_len = arg1
                    st = 0
                except ValueError:
                    st = 4
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, st, seq, arg0, arg1), addr)
            elif cmd == pf.PV_CMD_FLASH_DAT:
                self.stage[arg0:arg0 + len(pay)] = pay
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, 0, seq, arg0, len(pay)), addr)
            elif cmd == pf.PV_CMD_FLASH_CMT:
                crc = zlib.crc32(self.stage) & 0xFFFFFFFF
                st = 0 if crc == arg0 else 3
                if st == 0:
                    self.flash[self.stage_off:self.stage_off + self.stage_len] = self.stage
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, st, seq, 0, crc), addr)
            elif cmd == pf.PV_CMD_REBOOT:
                self.sock.sendto(struct.pack(pf.PV_HDR_FMT, b"pt", cmd, 0, seq, 0, 0), addr)

    def stop(self) -> None:
        self.running = False
        self.sock.close()


class TestPanoFlash(unittest.TestCase):
    def test_protected_sectors_and_validators(self) -> None:
        gw = make_dummy_gateware(256)
        pf.validate_gateware(gw)
        app = make_dummy_ptfw(128)
        pf.validate_ptfw(app)

        # Allowed slots
        pf.validate_protected_write("g1", 0x000000, 0x0C0000)
        pf.validate_protected_write("g2", 0x480000, 0x100000)
        pf.validate_protected_write("g2c", 0x5B0000, 0x020000)

        # Forbidden Golden / Factory MAC / Loader Settings
        with self.assertRaises(ValueError):
            pf.validate_protected_write("g2", 0x000000, 0x1000)  # G2 Golden
        with self.assertRaises(ValueError):
            pf.validate_protected_write("g2", 0x8C0000, 0x1000)  # G2 Factory MAC
        with self.assertRaises(ValueError):
            pf.validate_protected_write("g2c", 0x7F0000, 0x1000)  # G2C Loader settings
        with self.assertRaises(ValueError):
            pf.validate_protected_write("g1", 0x0F0000, 0x1000)  # PTCF config

    def test_panovnc_udp_probe_backup_flash(self) -> None:
        srv = MockPanoVncUdpServer(sys_id=pf.SYS_ID_G2)
        srv.start()
        try:
            info = pf.probe_panovnc("127.0.0.1", srv.port)
            self.assertIsNotNone(info)
            assert info is not None
            self.assertEqual(info["board"], "g2")

            with tempfile.TemporaryDirectory() as td:
                td_p = pathlib.Path(td)
                gw_path = td_p / "gw.bin"
                app_path = td_p / "app.ptfw"
                bak_path = td_p / "bak.bin"
                gw_bytes = make_dummy_gateware(256)
                app_bytes = make_dummy_ptfw(128)
                gw_path.write_bytes(gw_bytes)
                app_path.write_bytes(app_bytes)

                args_fl = argparse.Namespace(
                    host="127.0.0.1", proto="panovnc", udp_port=srv.port, tnp_port=8321,
                    board="auto", gateware=str(gw_path), app=str(app_path),
                    mac=None, write_ptcf=False, reboot=False, batch=16, dry_run=False,
                )
                self.assertEqual(pf.cmd_flash(args_fl), 0)
                self.assertEqual(bytes(srv.flash[0x480000:0x480000 + len(gw_bytes)]), gw_bytes)
                self.assertEqual(bytes(srv.flash[0x900000:0x900000 + len(app_bytes)]), app_bytes)
                self.assertEqual(bytes(srv.flash[0:16]), b"GOLDEN_PROTECTED")

                args_bk = argparse.Namespace(
                    host="127.0.0.1", proto="panovnc", udp_port=srv.port, tnp_port=8321,
                    offset="0x000000", size="0x200", output=str(bak_path), batch=16,
                )
                self.assertEqual(pf.cmd_backup(args_bk), 0)
                self.assertEqual(bak_path.read_bytes()[:16], b"GOLDEN_PROTECTED")
        finally:
            srv.stop()


if __name__ == "__main__":
    unittest.main(verbosity=2)
