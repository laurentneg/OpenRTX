#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Loadable apps of the C62 (apps/README.md) over the PC link, as the Apps
tab of C62 Studio does. The radio only needs to be on, out of any app.

  python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 list
  python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 install apps/build/pocsag.capp
  python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 install x.capp --slot 4
  python3 scripts/c62/c62_apps.py -p /dev/ttyUSB0 remove 4
  python3 scripts/c62/c62_apps.py info apps/build/*.capp

An app already installed is replaced in its own slot; otherwise the first
free slot is used. Slots are numbered 1 to 8, as in Studio.
"""

from __future__ import annotations

import argparse
import os
import random
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, ".."))
sys.path.insert(0, os.path.join(HERE, "..", "..", "apps", "sdk"))

import mkcapp  # noqa: E402  (apps/sdk/mkcapp.py: header and CRC)

HDR = 84


def _link_class():
    import c62_codeplug as cpl

    class AppLink(cpl.Ocpl):
        """OCPL with the app slots the hello reply announces."""

        apps = None
        # The DSP writes its own log lines on the cable (the firmware
        # cannot mute them): small read replies and more tries get
        # through, as C62 Studio does.
        RETRIES = 8
        READ_MAX = 256

        def _send(self, cmd: int, payload: bytes = b""):
            # The DSP lines come every 280 ms; a random wait keeps the
            # tries from all landing on one.
            if cmd == ord("R"):
                time.sleep(random.uniform(0, 0.14))
            super()._send(cmd, payload)

        def _hello(self, pay: bytes):
            res = super()._hello(pay)
            self.apps = None
            if len(pay) >= 21:
                base, size = struct.unpack_from("<II", pay, 11)
                if size:
                    self.apps = (base, size, pay[19] * 4096)
            return res

        def _area(self, off: int, n: int):
            if self.apps is None:
                raise cpl.LinkError("this firmware has no app slots "
                                    "(update it first)")
            base, size, _slot = self.apps
            if off < base or off + n > base + size:
                raise ValueError("outside the app slots")

        def area_read(self, off: int, n: int) -> bytes:
            self._area(off, n)
            out = bytearray()
            while len(out) < n:
                k = min(self.max_read, self.READ_MAX, n - len(out))
                o = off + len(out)
                tmo = 0.5 + (k + 16) * 10.0 / self.baud * 2
                pay = self._ask(
                    ord("R"), struct.pack("<IH", o, k), ord("r"), tmo,
                    "read at 0x%x" % o,
                    lambda p, o=o, k=k: (len(p) >= 4 + k and
                                         struct.unpack_from("<I", p)[0]
                                         == o))
                out += pay[4:4 + k]
            return bytes(out)

        def area_write(self, off: int, data: bytes):
            self._area(off, len(data))
            done = 0
            while done < len(data):
                k = min(self.max_write, len(data) - done)
                o = off + done
                tmo = 2.0 + (k + 16) * 10.0 / self.baud * 2
                self._ask(
                    ord("W"), struct.pack("<I", o) + data[done:done + k],
                    ord("w"), tmo, "write at 0x%x" % o,
                    lambda p, o=o, k=k: (len(p) >= 6 and
                                         struct.unpack_from("<IH", p)
                                         == (o, k)))
                done += k

        def slots(self):
            base, size, slot = self.apps
            return [base + i * slot for i in range(min(8, size // slot))]

    return AppLink


def read_slots(link):
    """One entry a slot: the header info, or None (free or damaged)."""
    out = []
    for off in link.slots():
        head = link.area_read(off, HDR)
        info = None
        magic, _abi, _h, size = struct.unpack_from("<IHHI", head)
        if magic == mkcapp.MAGIC and HDR <= size <= mkcapp.SLOT_SIZE:
            img = link.area_read(off, size)
            try:
                info = mkcapp.info(img)
                if mkcapp.crc_of(img) != info["crc"]:
                    info = None
            except ValueError:
                info = None
        out.append(info)
    return out


def describe(i: dict) -> str:
    flags = [t for bit, t in ((1, "RX"), (2, "TX"), (4, "serial"))
             if i["flags"] & bit]
    return "%-16s %-8s %6d B, RAM %6d B, %s" % (
        i["name"], i["version"], i["size"], i["ram"],
        ", ".join(flags) or "-")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawTextHelpFormatter)
    ap.add_argument("-p", "--port", help="serial port of the cable")
    ap.add_argument("-b", "--baud", type=int, default=115200)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list", help="apps installed on the radio")
    p = sub.add_parser("install", help="install .capp files")
    p.add_argument("files", nargs="+")
    p.add_argument("--slot", type=int, help="slot 1-8 (one file only)")
    p = sub.add_parser("remove", help="free a slot")
    p.add_argument("slot", type=int)
    p = sub.add_parser("info", help="check .capp files (no radio)")
    p.add_argument("files", nargs="+")
    args = ap.parse_args()

    if args.cmd == "info":
        for f in args.files:
            img = open(f, "rb").read()
            i = mkcapp.info(img)
            ok = mkcapp.crc_of(img) == i["crc"]
            print("%s: %s%s" % (f, describe(i), "" if ok else "  BAD CRC"))
        return

    images = []
    if args.cmd == "install":
        for f in args.files:
            img = open(f, "rb").read()
            i = mkcapp.info(img)
            if mkcapp.crc_of(img) != i["crc"]:
                sys.exit("%s: bad CRC" % f)
            images.append((f, img, i))
        if args.slot is not None and len(images) != 1:
            sys.exit("--slot takes one file")
    if not args.port:
        sys.exit("-p PORT is needed to reach the radio")

    link = _link_class()(args.port, args.baud)
    try:
        link.open_link()
        slots = read_slots(link)
        if args.cmd == "remove":
            s = args.slot - 1
            if not 0 <= s < len(slots):
                sys.exit("slot 1-%d" % len(slots))
            link.area_write(link.slots()[s], b"\xff" * 4096)
            print("slot %d freed" % args.slot)
        elif args.cmd == "install":
            used = set()
            for f, img, i in images:
                if args.slot is not None:
                    s = args.slot - 1
                else:
                    s = next((k for k, x in enumerate(slots)
                              if x and x["name"] == i["name"]
                              and k not in used), None)
                    if s is None:
                        s = next((k for k, x in enumerate(slots)
                                  if x is None and k not in used), None)
                if s is None or not 0 <= s < len(slots):
                    sys.exit("no free slot for %s" % f)
                used.add(s)
                link.area_write(link.slots()[s], img)
                if link.area_read(link.slots()[s], len(img)) != img:
                    sys.exit("%s: read back differs" % f)
                print("slot %d: %s" % (s + 1, describe(i)))
            slots = read_slots(link)
        for k, x in enumerate(slots):
            print("%d  %s" % (k + 1, describe(x) if x else "-"))
        link.quit()
    finally:
        link.close()


if __name__ == "__main__":
    main()
