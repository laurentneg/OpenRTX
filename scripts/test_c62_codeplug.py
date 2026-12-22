#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Tests for c62_codeplug.py (OCPL host side) against a fake radio:
python3 scripts/test_c62_codeplug.py

The fake radio answers as platform/targets/c62/c62_codeplug_link.c
does, and sleeps until it sees the wake burst (as the PTT pad watch in
platform.c), unless its PC link app is "open". Faults can be injected:
replies lost, replies corrupted, CRC errors reported by the radio.
"""

import os
import struct
import sys
import time
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c62_codeplug as oc  # noqa: E402

MAX_READ = 4096
WAKE_BYTES = 50  # ~500 edges of 0x55


class FakeRadio:
    """A pyserial-like object: the host writes, the radio answers."""

    def __init__(self, app_open=False):
        self.timeout = 0.05
        self.dtr = True
        self.rts = True
        self.awake = app_open
        self.run55 = 0
        self.rx = bytearray()       # host -> radio, not yet parsed
        self.tx = bytearray()       # radio -> host
        self.part = bytearray(os.urandom(oc.PART_SIZE))
        self.drop = set()           # reply numbers to lose
        self.corrupt = set()        # reply numbers to garble
        self.nak = set()            # request numbers answered with e/CRC
        self.replies = 0
        self.requests = 0
        self.committed = False
        self.quit = False

    # pyserial side
    @property
    def in_waiting(self):
        return len(self.tx)

    def reset_input_buffer(self):
        self.tx.clear()

    def flush(self):
        pass

    def read(self, n=1):
        if not self.tx:
            time.sleep(0.001)
            return b""
        out = bytes(self.tx[:n])
        del self.tx[:n]
        return out

    def write(self, data):
        if not self.awake:
            for b in data:
                self.run55 = self.run55 + 1 if b == 0x55 else 0
                if self.run55 >= WAKE_BYTES:
                    self.awake = True
                    self.run55 = 0
                    # the bytes before the pad became the UART are lost
            return len(data)
        self.rx.extend(data)
        self._parse()
        return len(data)

    # radio side
    def _reply(self, cmd, pay=b""):
        n = self.replies
        self.replies += 1
        f = bytearray(oc.frame(cmd, pay))
        if n in self.drop:
            return
        if n in self.corrupt:
            f[len(f) // 2] ^= 0xFF
        self.tx.extend(f)

    def _parse(self):
        buf = self.rx
        while True:
            i = buf.find(oc.SYNC)
            if i < 0:
                del buf[:-1]
                return
            del buf[:i]
            if len(buf) < 5:
                return
            plen = buf[3] | (buf[4] << 8)
            need = 7 + plen
            if plen > 4 + 4096:
                del buf[0]
                continue
            if len(buf) < need:
                return
            body = bytes(buf[2:5 + plen])
            got = buf[5 + plen] | (buf[6 + plen] << 8)
            del buf[:need]
            req = self.requests
            self.requests += 1
            if oc.crc_ccitt(body) != got or req in self.nak:
                self._reply(ord("e"), b"\x01")
                continue
            self._dispatch(body[0], body[3:])

    def _dispatch(self, cmd, pay):
        if cmd == ord("H"):
            self._reply(ord("h"), struct.pack(
                "<BIHHH", 3, oc.PART_SIZE, oc.PAGE, oc.CODEPLUG_SPAN & 0xFFFF,
                MAX_READ))
        elif cmd == ord("R"):
            off, n = struct.unpack_from("<IH", pay)
            self._reply(ord("r"), pay[:4] + bytes(self.part[off:off + n]))
        elif cmd == ord("W"):
            off = struct.unpack_from("<I", pay)[0]
            data = pay[4:]
            self.part[off:off + len(data)] = data
            self._reply(ord("w"), struct.pack("<IH", off, len(data)))
        elif cmd == ord("C"):
            self._reply(ord("c"), b"\x00")
            self.committed = True
        elif cmd == ord("Q"):
            self._reply(ord("q"))
            self.quit = True
            self.awake = False


class OcplTest(unittest.TestCase):
    def test_hello_channel_area(self):
        """The channel area at bytes 21..28, after the apps (11..20)."""
        link = oc.Ocpl(ser=FakeRadio())
        base = struct.pack("<BIHHH", 3, oc.PART_SIZE, oc.PAGE,
                           oc.CODEPLUG_SPAN & 0xFFFF, MAX_READ)
        apps = bytes(range(1, 11))
        link._hello(base + apps)
        self.assertIsNone(link.chan_area)
        self.assertEqual(link.codeplug_ranges(), [(0, oc.CODEPLUG_SPAN)])
        link._hello(base + apps + struct.pack("<II", 0x78000, 0x28000))
        self.assertEqual(link.chan_area, (0x78000, 0x28000))
        self.assertEqual(link.codeplug_ranges(),
                         [(0, oc.CODEPLUG_SPAN), (0x78000, 0x28000)])
        # Outside the partition: ignored
        link._hello(base + apps + struct.pack("<II", 0x90000, 0x28000))
        self.assertIsNone(link.chan_area)

    def test_wakes_the_radio_without_the_app(self):
        radio = FakeRadio(app_open=False)
        link = oc.Ocpl(ser=radio)
        ver, size, _page = link.open_link()
        self.assertEqual(ver, 3)
        self.assertEqual(size, oc.PART_SIZE)
        self.assertEqual(link.max_read, MAX_READ)
        self.assertFalse(radio.dtr)
        self.assertFalse(radio.rts)

    def test_app_open_still_works(self):
        radio = FakeRadio(app_open=True)
        link = oc.Ocpl(ser=radio)
        link.open_link()
        self.assertEqual(link.read_range(0, 8192), bytes(radio.part[:8192]))

    def test_silent_radio_gives_a_clear_error(self):
        radio = FakeRadio()
        radio.write = lambda data: len(data)    # cable unplugged
        link = oc.Ocpl(ser=radio)
        link.HELLO_S = 0.3
        with self.assertRaises(TimeoutError) as ctx:
            link.open_link()
        self.assertIn("is it on", str(ctx.exception))

    def test_reads_the_codeplug_through_lost_and_bad_replies(self):
        radio = FakeRadio()
        link = oc.Ocpl(ser=radio)
        link.open_link()
        radio.drop = {3, 7}
        radio.corrupt = {5}
        radio.nak = {9}
        t0 = time.monotonic()
        data = link.read_range(0, link.span)
        self.assertEqual(data, bytes(radio.part[:link.span]))
        # 16 blocks of 4 KiB; the retries cost well under 10 s
        self.assertLess(time.monotonic() - t0, 10.0)
        link.quit()
        self.assertTrue(radio.quit)

    def test_late_reply_is_not_taken_for_the_next_block(self):
        radio = FakeRadio()
        link = oc.Ocpl(ser=radio)
        link.open_link()
        # Reply 1 (first R) is lost; its retry answers. Then a stale
        # reply for offset 0 sits in front of the one for 4096.
        radio.drop = {1}
        first = link.read_range(0, 4096)
        radio.tx.extend(oc.frame(ord("r"), struct.pack("<I", 0) +
                                 bytes(radio.part[:4096])))
        second = link.read_range(4096, 4096)
        self.assertEqual(first, bytes(radio.part[:4096]))
        self.assertEqual(second, bytes(radio.part[4096:8192]))

    def test_writes_and_commits(self):
        radio = FakeRadio()
        link = oc.Ocpl(ser=radio)
        link.open_link()
        radio.drop = {2}
        img = bytes(range(256)) * (oc.CODEPLUG_SPAN // 256)
        link.write_range(0, img, commit=True)
        self.assertEqual(bytes(radio.part[:len(img)]), img)
        self.assertTrue(radio.committed)

    def test_gives_up_after_the_retries(self):
        radio = FakeRadio()
        link = oc.Ocpl(ser=radio)
        link.open_link()
        radio.drop = set(range(1, 100))
        with self.assertRaises(oc.LinkError) as ctx:
            link.read_range(0x3000, 1024)
        self.assertIn("0x3000", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
