#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Live codeplug transfer for OpenRTX on the Retevis C62 (OCPL protocol).

The radio only needs to be on: the script wakes its PC link with a
burst on the cable (Menu > Apps > PC link also works). Then:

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
VERSION = 3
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


class LinkError(IOError):
    """The radio did not answer, or answered wrong, after the retries."""


class Ocpl:
    """
    OCPL on a serial port. Give a port name, or an open pyserial-like
    object (CHIRP's pipe) with ser=.

    open_link() wakes the radio: a burst of 0x55 on the cable, seen on
    the PTT pad, starts the PC link by itself (no key on the radio), then
    H is repeated until the radio answers. Menu > Apps > PC link still
    works: the burst is then taken as noise. Every block is sent again
    up to RETRIES times before giving up.
    """

    WAKE_S = 0.2        # 0x55 burst, ~2300 bytes at 115200
    HELLO_S = 3.0       # H repeated for this long
    HELLO_EVERY = 0.1
    RETRIES = 3

    def __init__(self, port: str | None = None, baud: int = 115200,
                 timeout: float = 2.0, ser=None):
        if ser is None:
            ser = serial.Serial(port, baud, timeout=0.05)
            self._own = True
        else:
            self._own = False
        self.ser = ser
        self.baud = baud
        self.timeout = timeout
        self.version = 0
        self.span = CODEPLUG_SPAN
        # (offset, size) of the memory channel area, from the hello of a
        # firmware that has one (512 channels), else None
        self.chan_area = None
        self.max_read = READ_CHUNK
        self.max_write = WRITE_CHUNK
        self._buf = bytearray()
        try:
            self.ser.timeout = 0.05
        except Exception:
            pass
        # DTR/RTS at rest: cskburn uses them to reset the radio.
        for name in ("dtr", "rts"):
            try:
                setattr(self.ser, name, False)
            except Exception:
                pass
        self._flush_in()

    def close(self):
        if self._own:
            self.ser.close()

    # -- low level ----------------------------------------------------

    def _flush_in(self):
        self._buf.clear()
        try:
            self.ser.reset_input_buffer()
        except Exception:
            pass

    def _send(self, cmd: int, payload: bytes = b""):
        self.ser.write(frame(cmd, payload))
        try:
            self.ser.flush()
        except Exception:
            pass

    def _pull(self):
        try:
            n = self.ser.in_waiting
        except Exception:
            n = 0
        chunk = self.ser.read(n if n > 0 else 1)
        if chunk:
            self._buf.extend(chunk)
        return bool(chunk)

    def _take(self):
        """One complete frame from the buffer, or None."""
        buf = self._buf
        while True:
            i = buf.find(SYNC)
            if i < 0:
                if len(buf) > 1:
                    del buf[:-1]
                return None
            if i:
                del buf[:i]
            if len(buf) < 5:
                return None
            plen = buf[3] | (buf[4] << 8)
            if plen > 4 + max(WRITE_CHUNK, 4096) + 16:
                del buf[0]
                continue
            need = 2 + 3 + plen + 2
            if len(buf) < need:
                return None
            body = bytes(buf[2:5 + plen])
            got = buf[5 + plen] | (buf[6 + plen] << 8)
            if crc_ccitt(body) != got:
                del buf[0]          # resync on the next AA 55
                continue
            del buf[:need]
            return body[0], body[3:]

    def _wait(self, expect: int, timeout: float, match=None):
        """The reply expect (and match(pay) if given) within timeout."""
        deadline = time.monotonic() + timeout
        while True:
            got = self._take()
            if got is not None:
                cmd, pay = got
                if cmd == ord("e"):
                    raise LinkError("radio error %d" % (pay[0] if pay
                                                        else 0))
                if cmd == expect and (match is None or match(pay)):
                    return pay
                continue            # a late reply to an earlier try
            if time.monotonic() >= deadline:
                return None
            self._pull()

    def _ask(self, cmd: int, payload: bytes, expect: int, timeout: float,
             what: str, match=None) -> bytes:
        last = None
        for _try in range(self.RETRIES):
            self._send(cmd, payload)
            try:
                pay = self._wait(expect, timeout, match)
            except LinkError as exc:
                last = exc
                self._flush_in()
                continue
            if pay is not None:
                return pay
            self._flush_in()
        raise LinkError("%s: no reply after %d tries%s" %
                        (what, self.RETRIES,
                         " (%s)" % last if last else ""))

    # -- protocol -----------------------------------------------------

    def open_link(self):
        """Wake the radio and say hello; returns (version, size, page)."""
        self._flush_in()
        n = int(self.baud * self.WAKE_S / 10)
        self.ser.write(b"\x55" * n)
        try:
            self.ser.flush()
        except Exception:
            pass
        time.sleep(0.05)
        self._flush_in()
        deadline = time.monotonic() + self.HELLO_S
        while True:
            self._send(ord("H"))
            try:
                pay = self._wait(ord("h"), self.HELLO_EVERY)
            except LinkError:
                pay = None
            if pay is not None:
                return self._hello(pay)
            if time.monotonic() >= deadline:
                raise TimeoutError(
                    "The radio does not answer: is it on, with the cable "
                    "plugged in? (Or open Menu > Apps > PC link.)")

    hello = open_link

    def _hello(self, pay: bytes):
        if len(pay) < 7:
            raise LinkError("short hello")
        ver = pay[0]
        size = struct.unpack_from("<I", pay, 1)[0]
        page = struct.unpack_from("<H", pay, 5)[0]
        span = CODEPLUG_SPAN
        if len(pay) >= 9:
            span = struct.unpack_from("<H", pay, 7)[0] or CODEPLUG_SPAN
        if ver < 1 or ver > VERSION:
            raise LinkError("unsupported OCPL version %d" % ver)
        if size != PART_SIZE:
            raise LinkError("unexpected partition size 0x%x" % size)
        self.version = ver
        self.span = span
        self.max_read = 1024 if ver >= 2 else 512
        if len(pay) >= 11:
            self.max_read = struct.unpack_from("<H", pay, 9)[0] or 1024
        self.max_write = 4096 if ver >= 2 else 256
        self.chan_area = None
        if len(pay) >= 29:
            # 11..20: apps, 21..28: the channel area (offset, size)
            off, n = struct.unpack_from("<II", pay, 21)
            if n and off + n <= PART_SIZE:
                self.chan_area = (off, n)
        return ver, size, page

    def codeplug_ranges(self):
        """
        [(offset, length)] of the codeplug: the span (settings, identities,
        scan lists, and the 64 channels of an older firmware), then the
        channel area when the radio has one.
        """
        ranges = [(0, self.span)]
        if self.chan_area is not None:
            ranges.append(self.chan_area)
        return ranges

    def read_range(self, offset: int, length: int, progress=None) -> bytes:
        if offset < 0 or length < 0 or offset + length > PART_SIZE:
            raise ValueError("range outside storage partition")
        out = bytearray(length)
        done = 0
        while done < length:
            n = min(self.max_read, length - done)
            off = offset + done
            # 10 bits per byte, plus margin for the flash read
            tmo = 0.5 + (n + 16) * 10.0 / self.baud * 2
            pay = self._ask(
                ord("R"), struct.pack("<IH", off, n), ord("r"), tmo,
                "read at 0x%x" % off,
                lambda p, off=off, n=n: (len(p) >= 4 + n and
                                         struct.unpack_from("<I", p)[0]
                                         == off))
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
        done = 0
        while done < length:
            n = min(self.max_write, length - done)
            off = offset + done
            # Same page written again on a retry: harmless.
            tmo = 2.0 + (n + 16) * 10.0 / self.baud * 2
            self._ask(
                ord("W"), struct.pack("<I", off) + data[done:done + n],
                ord("w"), tmo, "write at 0x%x" % off,
                lambda p, off=off, n=n: (len(p) >= 6 and
                                         struct.unpack_from("<IH", p)
                                         == (off, n)))
            done += n
            if progress:
                progress(done, length)
        if commit:
            self.commit()

    def commit(self):
        """Ends the link; the radio reboots on the new codeplug."""
        self._send(ord("C"))
        try:
            self._wait(ord("c"), 1.0)
        except (LinkError, OSError):
            pass  # reboot may drop the port

    def quit(self):
        """Ends the link; the radio goes back to the screen it had."""
        self._send(ord("Q"))
        try:
            self._wait(ord("q"), 0.5)
        except (LinkError, OSError):
            pass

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
            link.quit()
            return 0
        if args.cmd == "read":
            if not args.file:
                sys.exit("read needs an output file")
            data = link.read_all(_bar)
            link.quit()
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
