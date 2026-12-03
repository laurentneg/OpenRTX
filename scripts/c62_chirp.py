#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export and import a C62 codeplug as a CHIRP-style CSV.

The file uses the generic CHIRP columns, plus OpenMode, Can and Module
for M17 and TETRA. It reads a full flash dump or the storage partition
and writes a partition image that is flashed only at 0x2B0000.
"""

import argparse
import csv
import struct
import sys

MAGIC = 0x584E504F
VERSION = 4
PART_OFF = 0x2B0000
PART_SIZE = 0xA0000
PAGE = 4096
CH_COUNT = 64
CH_SIZE = 100
STORE_SIZE = 7232
HDR_SIZE = 16
SETTINGS = 8
VFO_A = 98
CH_USED = 768
CHANNELS = 832
CALLSIGN = SETTINGS + 6

OP_FM = 1
OP_M17 = 3
OP_TETRA = 4
OP_AM = 5
BW_NARROW = 0
BW_WIDE = 1

TONES = [
    67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8,
    97.4, 100.0, 103.5, 107.2, 110.9, 114.8, 118.8, 123.0, 127.3, 131.8,
    136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9, 171.3,
    173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5,
    206.5, 210.7, 218.1, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1,
]

COLUMNS = [
    "Location", "Name", "Frequency", "Duplex", "Offset", "Tone",
    "rToneFreq", "cToneFreq", "Mode", "Power", "OpenMode", "Can",
    "Module",
]


def crc_ccitt(data):
    crc = 0
    for byte in data:
        x = ((crc >> 8) ^ byte) & 0xFFFF
        x ^= x >> 4
        crc = ((crc << 8) ^ (x << 12) ^ (x << 5) ^ x) & 0xFFFF
    return crc


def slot_span():
    n = HDR_SIZE + STORE_SIZE
    n = (n + 3) & ~3
    return (n + PAGE - 1) & ~(PAGE - 1)


def partition_bytes(blob):
    if len(blob) >= PART_OFF + PART_SIZE:
        return bytearray(blob[PART_OFF:PART_OFF + PART_SIZE])
    if len(blob) >= HDR_SIZE + STORE_SIZE:
        raw = bytearray(blob[:PART_SIZE])
        if len(raw) < PART_SIZE:
            raw.extend(b"\xff" * (PART_SIZE - len(raw)))
        return raw
    raise ValueError("file is too small to hold a codeplug")


def parse_slot(part, index):
    off = index * slot_span()
    if off + HDR_SIZE + STORE_SIZE > len(part):
        return None
    magic, seq, ver, length, crc, _res = struct.unpack_from(
        "<IIHHHH", part, off)
    if magic != MAGIC or ver != VERSION or length != STORE_SIZE or seq == 0:
        return None
    img = bytes(part[off + HDR_SIZE:off + HDR_SIZE + STORE_SIZE])
    if crc_ccitt(img) != crc:
        return None
    inner = struct.unpack_from("<H", img, 6)[0]
    if crc_ccitt(img[SETTINGS:]) != inner:
        return None
    if struct.unpack_from("<I", img, 0)[0] != MAGIC:
        return None
    return seq, bytearray(img)


def best_image(part):
    found = []
    for i in range(2):
        slot = parse_slot(part, i)
        if slot is not None:
            found.append(slot)
    if not found:
        return None
    found.sort(key=lambda item: item[0])
    return found[-1][1]


def cstr(raw):
    return raw.split(b"\x00", 1)[0].decode("latin1", "replace")


def put_cstr(buf, off, size, text):
    raw = text.encode("latin1", "replace")[:size]
    buf[off:off + size] = raw + b"\x00" * (size - len(raw))


def tone_index(hz):
    if hz is None or hz <= 0:
        return 0
    best = min(range(len(TONES)), key=lambda i: abs(TONES[i] - hz))
    return best


def mhz(text):
    text = (text or "").strip()
    if not text:
        return 0
    return int(round(float(text) * 1_000_000))


def hz_text(value):
    if value <= 0:
        return ""
    return ("%.1f" % value).rstrip("0").rstrip(".")


def channel_row(img, index):
    if img[CH_USED + index] == 0:
        return None
    base = CHANNELS + index * CH_SIZE
    mode = img[base]
    flags = img[base + 1]
    bw = flags & 0x3
    module = (flags >> 3) & 0x1F
    power = struct.unpack_from("<I", img, base + 2)[0]
    rx = struct.unpack_from("<I", img, base + 6)[0]
    tx = struct.unpack_from("<I", img, base + 10)[0]
    name = cstr(bytes(img[base + 16:base + 48]))[:16]
    fm = img[base + 89:base + 91]
    rx_en = fm[0] & 1
    rx_tone = (fm[0] >> 1) & 0x7F
    tx_en = fm[1] & 1
    tx_tone = (fm[1] >> 1) & 0x7F
    can = img[base + 89] & 0x0F
    if mode == OP_M17:
        open_mode = "M17"
        chirp_mode = "FM"
    elif mode == OP_TETRA:
        open_mode = "T"
        chirp_mode = "FM"
    elif mode == OP_AM:
        open_mode = "AM"
        chirp_mode = "AM"
    else:
        open_mode = "FM"
        chirp_mode = "NFM" if bw == BW_NARROW else "FM"
    duplex = ""
    offset = 0.0
    if rx and tx and tx != rx:
        duplex = "+" if tx > rx else "-"
        offset = abs(tx - rx) / 1_000_000
    if mode == OP_FM and tx_en and rx_en:
        tone = "TSQL"
    elif mode == OP_FM and tx_en:
        tone = "Tone"
    elif mode == OP_FM and rx_en:
        tone = "RX"
    else:
        tone = ""
        tx_en = False
        rx_en = False
    letter = chr(ord("A") + module - 1) if 1 <= module <= 26 else ""
    return {
        "Location": index + 1,
        "Name": name,
        "Frequency": "%.6f" % (rx / 1_000_000),
        "Duplex": duplex,
        "Offset": "%.6f" % offset,
        "Tone": tone,
        "rToneFreq": hz_text(TONES[tx_tone] if tx_en else 0),
        "cToneFreq": hz_text(TONES[rx_tone] if rx_en else 0),
        "Mode": chirp_mode,
        "Power": "%.3f" % (power / 1000.0),
        "OpenMode": open_mode,
        "Can": can if mode == OP_M17 else "",
        "Module": letter if mode == OP_M17 else "",
    }


def blank_image():
    img = bytearray(STORE_SIZE)
    struct.pack_into("<IHH", img, 0, MAGIC, VERSION, 0)
    img[SETTINGS] = 100
    img[SETTINGS + 1] = 255
    img[SETTINGS + 2] = 4
    put_cstr(img, CALLSIGN, 10, "N0CALL")
    img[SETTINGS + 16] = 6
    img[SETTINGS + 17] = 0x10
    put_cstr(img, SETTINGS + 31, 53, "OpenRTX")
    img[SETTINGS + 86] = 2
    img[SETTINGS + 88] = 1
    img[SETTINGS + 89] = 6
    return img


def apply_row(img, row):
    loc = int(row.get("Location") or "0")
    if loc < 1 or loc > CH_COUNT:
        raise ValueError("location out of 1..64: %s" % loc)
    index = loc - 1
    base = CHANNELS + index * CH_SIZE
    img[base:base + CH_SIZE] = b"\x00" * CH_SIZE
    open_mode = (row.get("OpenMode") or "FM").strip().upper()
    chirp_mode = (row.get("Mode") or "FM").strip().upper()
    if open_mode in ("T", "TETRA"):
        mode = OP_TETRA
    elif open_mode == "M17":
        mode = OP_M17
    elif open_mode == "AM" or chirp_mode == "AM":
        mode = OP_AM
    else:
        mode = OP_FM
    bw = BW_NARROW if chirp_mode == "NFM" else BW_WIDE
    letter = (row.get("Module") or "").strip().upper()[:1]
    mod = (ord(letter) - ord("A") + 1) if ("A" <= letter <= "Z") else 0
    flags = (bw & 3) | ((mod & 0x1F) << 3)
    rx = mhz(row.get("Frequency"))
    offset = mhz(row.get("Offset"))
    duplex = (row.get("Duplex") or "").strip()
    if duplex == "+":
        tx = rx + offset
    elif duplex == "-":
        tx = rx - offset if rx > offset else rx
    else:
        tx = rx
    try:
        power = float((row.get("Power") or "1").rstrip("Ww"))
    except ValueError:
        power = 1.0
    power_mw = max(0, int(round(power * 1000)))
    img[base] = mode
    img[base + 1] = flags
    struct.pack_into("<I", img, base + 2, power_mw & 0xFFFFFFFF)
    struct.pack_into("<I", img, base + 6, rx & 0xFFFFFFFF)
    struct.pack_into("<I", img, base + 10, tx & 0xFFFFFFFF)
    put_cstr(img, base + 16, 32, (row.get("Name") or "")[:16])
    if mode == OP_FM:
        tone = (row.get("Tone") or "").strip()
        tx_hz = float(row["rToneFreq"]) if row.get("rToneFreq") else 0
        rx_hz = float(row["cToneFreq"]) if row.get("cToneFreq") else 0
        tx_en = tone in ("Tone", "TSQL") and tx_hz > 0
        rx_en = tone in ("TSQL", "RX") and rx_hz > 0
        img[base + 89] = (tone_index(rx_hz) << 1) | (1 if rx_en else 0)
        img[base + 90] = (tone_index(tx_hz) << 1) | (1 if tx_en else 0)
    elif mode == OP_M17:
        try:
            can = int(row.get("Can") or "0")
        except ValueError:
            can = 0
        can &= 0x0F
        img[base + 89] = can | (can << 4)
    img[base + 98] = 1
    img[CH_USED + index] = 1


def seal(img, sequence):
    struct.pack_into("<IHH", img, 0, MAGIC, VERSION, 0)
    inner = crc_ccitt(img[SETTINGS:])
    struct.pack_into("<H", img, 6, inner)
    hdr = struct.pack("<IIHHHH", MAGIC, sequence, VERSION, STORE_SIZE,
                      crc_ccitt(bytes(img)), 0)
    return hdr


def write_partition(img, sequence, path):
    part = bytearray(b"\xff" * PART_SIZE)
    hdr = seal(img, sequence)
    off = 0
    part[off:off + HDR_SIZE] = hdr
    part[off + HDR_SIZE:off + HDR_SIZE + STORE_SIZE] = img
    with open(path, "wb") as out:
        out.write(part)


def read_callsign(img):
    return cstr(bytes(img[CALLSIGN:CALLSIGN + 10]))


def cmd_export(src, dst):
    with open(src, "rb") as inp:
        blob = inp.read()
    img = best_image(partition_bytes(blob))
    if img is None:
        raise SystemExit("no valid codeplug in %s" % src)
    with open(dst, "w", newline="") as out:
        out.write("# Callsign,%s\n" % read_callsign(img))
        writer = csv.DictWriter(out, COLUMNS, lineterminator="\n")
        writer.writeheader()
        for i in range(CH_COUNT):
            row = channel_row(img, i)
            if row is not None:
                writer.writerow(row)


def cmd_import(csv_path, dst, base):
    if base:
        with open(base, "rb") as inp:
            img = best_image(partition_bytes(inp.read()))
        if img is None:
            img = blank_image()
        seq = 1
    else:
        img = blank_image()
        seq = 1
    img[CH_USED:CH_USED + CH_COUNT] = b"\x00" * CH_COUNT
    img[CHANNELS:CHANNELS + CH_COUNT * CH_SIZE] = (
        b"\x00" * (CH_COUNT * CH_SIZE))
    with open(csv_path, newline="") as inp:
        text = inp.read()
    lines = []
    for line in text.splitlines():
        if line.startswith("# Callsign,"):
            put_cstr(img, CALLSIGN, 10, line.split(",", 1)[1].strip())
            continue
        if line.startswith("#"):
            continue
        lines.append(line)
    reader = csv.DictReader(lines)
    for row in reader:
        if not (row.get("Location") or "").strip():
            continue
        apply_row(img, row)
    write_partition(img, seq, dst)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)
    exp = sub.add_parser("export")
    exp.add_argument("bin")
    exp.add_argument("csv")
    imp = sub.add_parser("import")
    imp.add_argument("csv")
    imp.add_argument("bin")
    imp.add_argument("--from", dest="base",
                     help="existing dump whose VFOs and lists are kept")
    args = parser.parse_args()
    if args.cmd == "export":
        cmd_export(args.bin, args.csv)
    else:
        cmd_import(args.csv, args.bin, args.base)


if __name__ == "__main__":
    main()
