#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Live codeplug transfer for OpenRTX on the Retevis C62 (OCPL protocol).

On the radio: Menu > Apps > PC link (screen stays on). Then:

  python3 scripts/c62_codeplug.py -p /dev/ttyUSB0 read  storage.bin
  python3 scripts/c62_codeplug.py -p COM3          write storage.bin

Upload (write) reboots the radio when finished. Baud 115200 8N1.
"""

from __future__ import annotations

import argparse
import struct
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("Need pyserial: pip install pyserial")

PART_SIZE = 0xA0000
# Channels / settings / identities / scan lists (contacts live above).
CODEPLUG_SPAN = 0x10000
PAGE = 4096
VERSION = 2
SYNC = b"\xaa\x55"
READ_CHUNK = 1024
WRITE_CHUNK = 4096


def crc_ccitt(data: bytes) -> int:
    """Same as openrtx/src/core/crc.c crc_ccitt()."""
    crc = 0
    for b in data:
        x = ((crc >> 8) ^ b) & 0xFF
        x ^= x >> 4
        crc = ((crc << 8) ^ (x << 12) ^ (x << 5) ^ x) & 0xFFFF
    return crc


def frame(cmd: int, payload: bytes = b"") -> bytes:
    body = bytes([cmd, len(payload) & 0xFF, (len(payload) >> 8) & 0xFF]) + payload
    c = crc_ccitt(body)
    return SYNC + body + bytes([c & 0xFF, (c >> 8) & 0xFF])


class Ocpl:
    def __init__(self, port: str, baud: int = 115200, timeout: float = 2.0):
        self.ser = serial.Serial(port, baud, timeout=timeout)
        self.ser.reset_input_buffer()
        time.sleep(0.05)

    def close(self):
        self.ser.close()

    def _read_frame(self, expect: int | None = None, timeout: float | None = None):
        deadline = time.monotonic() + (timeout if timeout is not None
                                       else self.ser.timeout)
        buf = bytearray()
        while time.monotonic() < deadline:
            chunk = self.ser.read(256)
            if chunk:
                buf.extend(chunk)
            while True:
                i = buf.find(SYNC)
                if i < 0:
                    if len(buf) > 2:
                        del buf[:-1]
                    break
                if i:
                    del buf[:i]
                if len(buf) < 5:
                    break
                plen = buf[3] | (buf[4] << 8)
                need = 2 + 3 + plen + 2
                if plen > 4200 or need > 4300:
                    del buf[0]
                    continue
                if len(buf) < need:
                    break
                body = bytes(buf[2:5 + plen])
                got = buf[5 + plen] | (buf[6 + plen] << 8)
                del buf[:need]
                if crc_ccitt(body) != got:
                    raise IOError("CRC error from radio")
                cmd = body[0]
                pay = body[3:]
                if cmd == ord("e"):
                    code = pay[0] if pay else 0
                    raise IOError("radio error %d" % code)
                if expect is not None and cmd != expect:
                    raise IOError("unexpected reply 0x%02x" % cmd)
                return cmd, pay
            time.sleep(0.01)
        raise TimeoutError("no reply from radio (PC link open?)")

    def hello(self):
        self.ser.write(frame(ord("H")))
        _cmd, pay = self._read_frame(ord("h"), timeout=3.0)
        if len(pay) < 7:
            raise IOError("short hello")
        ver = pay[0]
        size = struct.unpack_from("<I", pay, 1)[0]
        page = struct.unpack_from("<H", pay, 5)[0]
        span = CODEPLUG_SPAN
        if len(pay) >= 9:
            span = struct.unpack_from("<H", pay, 7)[0]
        if ver < 1 or ver > VERSION:
            raise IOError("unsupported OCPL version %d" % ver)
        if size != PART_SIZE:
            raise IOError("unexpected partition size 0x%x" % size)
        self.version = ver
        self.span = span if span else CODEPLUG_SPAN
        self.max_read = 1024 if ver >= 2 else 512
        self.max_write = 4096 if ver >= 2 else 256
        return ver, size, page

    def read_range(self, offset: int, length: int, progress=None) -> bytes:
        if offset < 0 or length < 0 or offset + length > PART_SIZE:
            raise ValueError("range outside storage partition")
        chunk = getattr(self, "max_read", READ_CHUNK)
        out = bytearray(length)
        done = 0
        while done < length:
            n = min(chunk, length - done)
            off = offset + done
            self.ser.write(frame(ord("R"), struct.pack("<IH", off, n)))
            if hasattr(self.ser, "flush"):
                self.ser.flush()
            _cmd, pay = self._read_frame(ord("r"), timeout=8.0)
            if len(pay) < 4 + n:
                raise IOError("short read at 0x%x" % off)
            roff = struct.unpack_from("<I", pay, 0)[0]
            if roff != off:
                raise IOError("offset mismatch")
            out[done:done + n] = pay[4:4 + n]
            done += n
            if progress:
                progress(done, length)
        return bytes(out)

    def write_range(self, offset: int, data: bytes, progress=None,
                    commit: bool = True):
        length = len(data)
        if offset < 0 or offset + length > PART_SIZE:
            raise ValueError("range outside storage partition")
        chunk = getattr(self, "max_write", WRITE_CHUNK)
        done = 0
        while done < length:
            n = min(chunk, length - done)
            off = offset + done
            self.ser.write(frame(ord("W"),
                                 struct.pack("<I", off) + data[done:done + n]))
            if hasattr(self.ser, "flush"):
                self.ser.flush()
            _cmd, pay = self._read_frame(ord("w"), timeout=15.0)
            if len(pay) < 6:
                raise IOError("short write ack")
            woff, wn = struct.unpack_from("<IH", pay, 0)
            if woff != off or wn != n:
                raise IOError("write ack mismatch")
            done += n
            if progress:
                progress(done, length)
        if commit:
            self.commit()

    def commit(self):
        self.ser.write(frame(ord("C")))
        try:
            self._read_frame(ord("c"), timeout=2.0)
        except (TimeoutError, OSError):
            pass  # reboot may drop the port

    def read_all(self, progress=None) -> bytes:
        return self.read_range(0, PART_SIZE, progress)

    def write_all(self, data: bytes, progress=None):
        if len(data) < PART_SIZE:
            data = data + b"\xff" * (PART_SIZE - len(data))
        self.write_range(0, data[:PART_SIZE], progress, commit=True)


def _bar(cur, total):
    pct = 100.0 * cur / total if total else 0
    sys.stderr.write("\r  %6.1f%%  (%u / %u)" % (pct, cur, total))
    sys.stderr.flush()
    if cur >= total:
        sys.stderr.write("\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("-p", "--port", required=True, help="serial port")
    ap.add_argument("-b", "--baud", type=int, default=115200)
    ap.add_argument("cmd", choices=("read", "write", "ping"))
    ap.add_argument("file", nargs="?", help="storage image (.bin)")
    args = ap.parse_args()

    link = Ocpl(args.port, args.baud)
    try:
        ver, size, page = link.hello()
        print("OCPL v%d, size 0x%x, page %d" % (ver, size, page),
              file=sys.stderr)
        if args.cmd == "ping":
            return 0
        if args.cmd == "read":
            if not args.file:
                sys.exit("read needs an output file")
            data = link.read_all(_bar)
            with open(args.file, "wb") as out:
                out.write(data)
            print("wrote %s (%d bytes)" % (args.file, len(data)))
        elif args.cmd == "write":
            if not args.file:
                sys.exit("write needs an input file")
            with open(args.file, "rb") as inp:
                data = inp.read()
            link.write_all(data, _bar)
            print("wrote radio; reboot")
    finally:
        link.close()
    return 0


if __name__ == "__main__":
    sys.exit(main() or 0)
