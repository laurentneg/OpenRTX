#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn a linked app image (objcopy -O binary) into a .capp file: check the
header (openrtx/include/apps/openrtx_app.h) and fill in its CRC-32."""

import struct
import sys
import zlib

MAGIC = 0x50504143
ABI = 1
RAM_BASE = 0x303A0000
RAM_SIZE = 0x20000
SLOT_SIZE = 0x8000
HDR_FMT = "<IHHIIIIIIHHI16s12s"
CRC_OFF = 12


def info(img: bytes) -> dict:
    """The header of a .capp image, checked (CRC included if filled)."""
    if len(img) < struct.calcsize(HDR_FMT):
        raise ValueError("too short for an app header")
    (magic, abi, hdr_size, size, crc, load, bss_s, bss_e, flags, minor,
     _r0, ops, name, ver) = struct.unpack_from(HDR_FMT, img)
    if magic != MAGIC:
        raise ValueError("not an OpenRTX app (magic 0x%08x)" % magic)
    if abi != ABI:
        raise ValueError("app ABI %d, this tool knows %d" % (abi, ABI))
    if size != len(img):
        raise ValueError("image size %d, header says %d" % (len(img), size))
    if size > SLOT_SIZE:
        raise ValueError("image of %d bytes, a slot holds %d"
                         % (size, SLOT_SIZE))
    if load != RAM_BASE or not (RAM_BASE + size <= bss_s <= bss_e
                                <= RAM_BASE + RAM_SIZE):
        raise ValueError("bad RAM layout")
    if not RAM_BASE < ops < RAM_BASE + size:
        raise ValueError("ops outside the image")
    return {"size": size, "crc": crc, "flags": flags, "ram": bss_e - load,
            "name": name.rstrip(b"\0").decode("ascii", "replace"),
            "version": ver.rstrip(b"\0").decode("ascii", "replace"),
            "min_host_minor": minor}


def crc_of(img: bytes) -> int:
    b = bytearray(img)
    b[CRC_OFF:CRC_OFF + 4] = b"\0\0\0\0"
    return zlib.crc32(bytes(b)) & 0xFFFFFFFF


def seal(img: bytes) -> bytes:
    info(img)
    b = bytearray(img)
    struct.pack_into("<I", b, CRC_OFF, crc_of(img))
    return bytes(b)


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: mkcapp.py app.bin app.capp")
    img = open(sys.argv[1], "rb").read()
    out = seal(img)
    open(sys.argv[2], "wb").write(out)
    i = info(out)
    print("%s %s: %d bytes in flash, %d bytes of RAM, flags 0x%x"
          % (i["name"], i["version"], i["size"], i["ram"], i["flags"]))


if __name__ == "__main__":
    main()
