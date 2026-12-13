#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Export and import a C62 codeplug as a CHIRP-style CSV.

The file uses the generic CHIRP columns, plus OpenMode, Can and Module
for M17 and TETRA, and Identity: the identity a channel transmits with
(0 or empty: the default identity, 1-8: Menu > Identities), Skip ("S":
left out of the memory scan and spectrum, as in CHIRP) and Banks (the
banks made on the radio, labels separated by ";"). Skip and Banks are
optional on import: without the column the radio's values stay. It reads a
full flash dump or the storage partition and writes a partition image
that is flashed only at 0x2B0000.

Storage images of versions 4 to 8 are read, at the current slots
(0x4000) or at the start of the partition (older firmware). An import
writes a version 4 image at the first slot; the firmware brings it to its
own version. With --from, the rest of the dump is kept: identities,
contacts, the EEPROM window, the scan ranges and banks.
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
# Image length of each storage version (c62_storage.c, c62_hdr_ok)
VERSION_SIZES = {4: 7232, 5: 7348, 6: 10780, 7: 11428, 8: 11460}
SLOTS_OFF = 0x4000          # after the 16 KiB EEPROM window
SLOT_SPAN = 12288           # header + version 8 image, page aligned
SLOTS_END = 0xA000
CH_DV = 7452                # dvChan_t ch_dv[64], from version 6
CH_DV_SIZE = 52
# Identity area (identities_c62.c): two pages, the higher sequence wins
ID_OFF = 0xC000
ID_MAGIC = b"OID1"
ID_REC = 48
ID_MAX = 8
ID_TABLE = ID_REC * ID_MAX + 4      # identities, default, flags, spare
ID_AREA = ID_TABLE + CH_COUNT + 4   # + channel identities, VFOs, spare
# Scan lists area (scan_ranges_c62.c): ranges, then banks and skip
SL_OFF = 0xE000
SL_MAGIC = b"OSL1"
RANGES_SIZE = 388
BANK_REC = 28
BANK_MAX = 10
BANK_LABEL = 10
BANKS_OFF = RANGES_SIZE
SKIP_OFF = BANKS_OFF + BANK_REC * BANK_MAX
BANKS_FLAGS = SKIP_OFF + 16
SL_AREA = RANGES_SIZE + BANK_REC * BANK_MAX + 20
SETTINGS = 8
VFO_A = 98
CH_USED = 768
CHANNELS = 832
CALLSIGN = SETTINGS + 6

OP_FM = 1
OP_M17 = 3
OP_TETRA = 4
OP_AM = 5
# Every mode of a channel: OpenMode name, mode byte, CHIRP mode
OPEN_MODES = {
    "FM": 1, "DMR": 2, "M17": 3, "T": 4, "AM": 5, "DSTAR": 6, "NXDN": 7,
    "DPMR": 8, "USB": 9, "LSB": 10, "YSF": 11, "AUTO": 12, "P25": 15,
}
OPEN_NAME = {v: k for k, v in OPEN_MODES.items()}
CHIRP_MODE = {
    "AM": "AM", "USB": "USB", "LSB": "LSB", "DMR": "DMR", "DSTAR": "DV",
    "YSF": "DN", "NXDN": "NXDN", "P25": "P25", "AUTO": "Auto",
    "M17": "DIG", "T": "DIG", "DPMR": "DIG",
}
# CHIRP mode to OpenMode; DIG is M17, TETRA or dPMR (OpenMode says)
FROM_CHIRP = {
    "FM": "FM", "NFM": "FM", "WFM": "FM", "AM": "AM", "NAM": "AM",
    "USB": "USB", "LSB": "LSB", "DMR": "DMR", "DV": "DSTAR", "DN": "YSF",
    "NXDN": "NXDN", "P25": "P25", "Auto": "AUTO",
}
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
    "Module", "Identity", "Skip", "Banks",
]


def crc_ccitt(data):
    crc = 0
    for byte in data:
        x = ((crc >> 8) ^ byte) & 0xFFFF
        x ^= x >> 4
        crc = ((crc << 8) ^ (x << 12) ^ (x << 5) ^ x) & 0xFFFF
    return crc


def partition_bytes(blob):
    if len(blob) >= PART_OFF + PART_SIZE:
        return bytearray(blob[PART_OFF:PART_OFF + PART_SIZE])
    if len(blob) >= HDR_SIZE + STORE_SIZE:
        raw = bytearray(blob[:PART_SIZE])
        if len(raw) < PART_SIZE:
            raw.extend(b"\xff" * (PART_SIZE - len(raw)))
        return raw
    raise ValueError("file is too small to hold a codeplug")


def parse_slot(part, off):
    if off + HDR_SIZE > len(part):
        return None
    magic, seq, ver, length, crc, _res = struct.unpack_from(
        "<IIHHHH", part, off)
    if magic != MAGIC or VERSION_SIZES.get(ver) != length or seq == 0:
        return None
    if off + HDR_SIZE + length > len(part):
        return None
    img = bytes(part[off + HDR_SIZE:off + HDR_SIZE + length])
    if crc_ccitt(img) != crc:
        return None
    inner = struct.unpack_from("<H", img, 6)[0]
    if crc_ccitt(img[SETTINGS:]) != inner:
        return None
    if struct.unpack_from("<IH", img, 0) != (MAGIC, ver):
        return None
    return seq, bytearray(img)


def best_image(part):
    """Newest image: the slots, else what older firmware left at 0."""
    found = []
    for off in (SLOTS_OFF, SLOTS_OFF + SLOT_SPAN):
        slot = parse_slot(part, off)
        if slot is not None:
            found.append(slot)
    if not found:
        for off in (0, 8192):
            slot = parse_slot(part, off)
            if slot is not None:
                found.append(slot)
    if not found:
        return None
    found.sort(key=lambda item: item[0])
    return found[-1][1]


def image_version(img):
    return struct.unpack_from("<H", img, 4)[0]


def read_identities(part):
    """Live identity area (bytearray of ID_AREA) and its sequence."""
    best = None
    for page in range(2):
        off = ID_OFF + page * PAGE
        if off + HDR_SIZE + ID_AREA > len(part):
            continue
        magic = bytes(part[off:off + 4])
        seq, length, crc = struct.unpack_from("<IHH", part, off + 4)
        if magic != ID_MAGIC or length != ID_AREA:
            continue
        if seq in (0, 0xFFFFFFFF):
            continue
        area = bytes(part[off + HDR_SIZE:off + HDR_SIZE + ID_AREA])
        if crc_ccitt(area) != crc:
            continue
        if best is None or seq > best[0]:
            best = (seq, bytearray(area))
    return best


def identity_labels(area):
    """(number, label, callsign) of the identities in use."""
    out = []
    for i in range(ID_MAX):
        rec = area[i * ID_REC:(i + 1) * ID_REC]
        if rec[26] != 1:
            continue
        out.append((i + 1, cstr(bytes(rec[0:12])).strip(),
                    cstr(bytes(rec[12:22])).strip()))
    return out


def write_identities(part, area, seq):
    """Write the area in page 0, page 1 erased: it is the live one."""
    hdr = ID_MAGIC + struct.pack("<IHHI", seq, ID_AREA, crc_ccitt(area), 0)
    page = bytearray(b"\xff" * PAGE)
    page[0:HDR_SIZE] = hdr
    page[HDR_SIZE:HDR_SIZE + ID_AREA] = area
    part[ID_OFF:ID_OFF + PAGE] = page
    part[ID_OFF + PAGE:ID_OFF + 2 * PAGE] = b"\xff" * PAGE


def read_scan_lists(part):
    """Live scan lists area (bytearray of SL_AREA) and its sequence."""
    best = None
    for page in range(2):
        off = SL_OFF + page * PAGE
        if off + HDR_SIZE > len(part):
            continue
        magic = bytes(part[off:off + 4])
        seq, length, crc = struct.unpack_from("<IHH", part, off + 4)
        if magic != SL_MAGIC or length < RANGES_SIZE or length > SL_AREA:
            continue
        if seq in (0, 0xFFFFFFFF):
            continue
        area = bytes(part[off + HDR_SIZE:off + HDR_SIZE + length])
        if crc_ccitt(area) != crc:
            continue
        if best is None or seq > best[0]:
            best = (seq, bytearray(area) + bytearray(SL_AREA - length))
    return best


def write_scan_lists(part, area, seq):
    """Write the area in page 0, page 1 erased: it is the live one."""
    hdr = SL_MAGIC + struct.pack("<IHHI", seq, SL_AREA, crc_ccitt(area), 0)
    page = bytearray(b"\xff" * PAGE)
    page[0:HDR_SIZE] = hdr
    page[HDR_SIZE:HDR_SIZE + SL_AREA] = area
    part[SL_OFF:SL_OFF + PAGE] = page
    part[SL_OFF + PAGE:SL_OFF + 2 * PAGE] = b"\xff" * PAGE


def bank_rec(area, slot):
    return BANKS_OFF + slot * BANK_REC


def bank_label(area, slot):
    off = bank_rec(area, slot)
    return cstr(bytes(area[off:off + BANK_LABEL]))


def bank_used(area, slot):
    return area[bank_rec(area, slot) + BANK_LABEL] == 1


def bank_has(area, slot, ch):
    off = bank_rec(area, slot) + 12
    return bank_used(area, slot) and bool(area[off + ch // 8] &
                                          (1 << (ch % 8)))


def set_bit(area, off, ch, on):
    if on:
        area[off + ch // 8] |= 1 << (ch % 8)
    else:
        area[off + ch // 8] &= ~(1 << (ch % 8)) & 0xFF


def channel_banks(area, ch):
    if area is None or not area[BANKS_FLAGS] & 1:
        return ""
    return ";".join(bank_label(area, b) for b in range(BANK_MAX)
                    if bank_has(area, b, ch))


def channel_skip(area, ch):
    if area is None or not area[BANKS_FLAGS] & 1:
        return ""
    return "S" if area[SKIP_OFF + ch // 8] & (1 << (ch % 8)) else ""


def bank_slot(area, label):
    """Slot of the bank of that label, made when it is new."""
    label = label[:BANK_LABEL]
    for b in range(BANK_MAX):
        if bank_used(area, b) and bank_label(area, b) == label:
            return b
    for b in range(BANK_MAX):
        if not bank_used(area, b):
            off = bank_rec(area, b)
            area[off:off + BANK_REC] = bytes(BANK_REC)
            put_cstr(area, off, BANK_LABEL, label)
            area[off + BANK_LABEL] = 1
            return b
    raise ValueError("%d banks at most: %s" % (BANK_MAX, label))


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


def channel_row(img, index, ids=None, sl=None):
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
    rx_tone = (fm[0] >> 1) & 0x7F
    tx_tone = (fm[1] >> 1) & 0x7F
    # A tone index past the table is no tone
    rx_en = fm[0] & 1 and rx_tone < len(TONES)
    tx_en = fm[1] & 1 and tx_tone < len(TONES)
    can = img[base + 89] & 0x0F
    open_mode = OPEN_NAME.get(mode, "FM")
    if open_mode == "FM":
        chirp_mode = "NFM" if bw == BW_NARROW else "FM"
    else:
        chirp_mode = CHIRP_MODE[open_mode]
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
        "Identity": (ids[ID_TABLE + index]
                     if ids is not None and ids[ID_TABLE + index] <= ID_MAX
                     else 0),
        "Skip": channel_skip(sl, index),
        "Banks": channel_banks(sl, index),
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


def row_identity(row):
    text = (row.get("Identity") or "").strip()
    if not text:
        return 0
    try:
        value = int(text)
    except ValueError:
        raise ValueError("identity is 0-8: %s" % text)
    if value < 0 or value > ID_MAX:
        raise ValueError("identity is 0-8: %s" % text)
    return value


def apply_row(img, row):
    loc = int(row.get("Location") or "0")
    if loc < 1 or loc > CH_COUNT:
        raise ValueError("location out of 1..64: %s" % loc)
    index = loc - 1
    base = CHANNELS + index * CH_SIZE
    img[base:base + CH_SIZE] = b"\x00" * CH_SIZE
    if len(img) >= CH_DV + CH_COUNT * CH_DV_SIZE:
        dv = CH_DV + index * CH_DV_SIZE
        img[dv:dv + CH_DV_SIZE] = b"\x00" * CH_DV_SIZE
    open_mode = (row.get("OpenMode") or "").strip().upper()
    chirp_mode = (row.get("Mode") or "FM").strip().upper()
    if open_mode == "TETRA":
        open_mode = "T"
    if open_mode in ("", "FM") and chirp_mode == "AM":
        open_mode = "AM"
    mode = OPEN_MODES.get(open_mode, OP_FM)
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
    version = image_version(img)
    if VERSION_SIZES.get(version) != len(img):
        raise ValueError("image of version %d is %d bytes" %
                         (version, len(img)))
    inner = crc_ccitt(img[SETTINGS:])
    struct.pack_into("<H", img, 6, inner)
    hdr = struct.pack("<IIHHHH", MAGIC, sequence, version, len(img),
                      crc_ccitt(bytes(img)), 0)
    return hdr


def write_partition(img, sequence, path, part=None):
    """Image at the first slot, the second slot erased."""
    if part is None:
        part = bytearray(b"\xff" * PART_SIZE)
    hdr = seal(img, sequence)
    part[SLOTS_OFF:SLOTS_END] = b"\xff" * (SLOTS_END - SLOTS_OFF)
    part[SLOTS_OFF:SLOTS_OFF + HDR_SIZE] = hdr
    part[SLOTS_OFF + HDR_SIZE:SLOTS_OFF + HDR_SIZE + len(img)] = img
    with open(path, "wb") as out:
        out.write(part)


def read_callsign(img):
    return cstr(bytes(img[CALLSIGN:CALLSIGN + 10]))


def cmd_export(src, dst):
    with open(src, "rb") as inp:
        blob = inp.read()
    part = partition_bytes(blob)
    img = best_image(part)
    if img is None:
        raise SystemExit("no valid codeplug in %s" % src)
    found = read_identities(part)
    ids = found[1] if found is not None else None
    lists = read_scan_lists(part)
    sl = lists[1] if lists is not None else None
    with open(dst, "w", newline="") as out:
        out.write("# Callsign,%s\n" % read_callsign(img))
        # For reading only: identities are edited on the radio.
        if ids is not None:
            for num, label, call in identity_labels(ids):
                out.write("# Identity %d,%s,%s\n" % (num, label, call))
        writer = csv.DictWriter(out, COLUMNS, lineterminator="\n")
        writer.writeheader()
        for i in range(CH_COUNT):
            row = channel_row(img, i, ids, sl)
            if row is not None:
                writer.writerow(row)


def cmd_import(csv_path, dst, base):
    part = None
    found = None
    if base:
        with open(base, "rb") as inp:
            part = partition_bytes(inp.read())
        img = best_image(part)
        if img is None:
            img = blank_image()
        found = read_identities(part)
        seq = 1
    else:
        img = blank_image()
        seq = 1
    lists = read_scan_lists(part) if part is not None else None
    chan_ids = [0] * CH_COUNT
    chan_skip = {}
    chan_banks = {}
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
    fields = reader.fieldnames or []
    for row in reader:
        if not (row.get("Location") or "").strip():
            continue
        apply_row(img, row)
        index = int(row["Location"]) - 1
        chan_ids[index] = row_identity(row)
        chan_skip[index] = (row.get("Skip") or "").strip().upper() == "S"
        chan_banks[index] = [b.strip() for b in
                             (row.get("Banks") or "").split(";")
                             if b.strip()]

    # Identity of each channel. The table and the VFOs of the dump stay;
    # without one, the radio makes identity 1 from its settings and a
    # channel naming a missing identity uses the default.
    if found is not None:
        id_seq, area = found[0] + 1, found[1]
    else:
        id_seq, area = 1, bytearray(ID_AREA)
    area[ID_TABLE:ID_TABLE + CH_COUNT] = bytes(chan_ids)
    if found is not None or any(chan_ids):
        if part is None:
            part = bytearray(b"\xff" * PART_SIZE)
        write_identities(part, area, id_seq)

    # Banks and Skip: from the columns there are, else the dump's. A
    # channel not in the file leaves its banks.
    has_skip = "Skip" in fields
    has_banks = "Banks" in fields
    if lists is not None or has_skip or has_banks:
        sl_seq = lists[0] + 1 if lists is not None else 1
        area = lists[1] if lists is not None else bytearray(SL_AREA)
        area[BANKS_FLAGS] |= 1
        for ch in range(CH_COUNT):
            keep = ch in chan_banks
            for b in range(BANK_MAX):
                if not keep or has_banks:
                    set_bit(area, bank_rec(area, b) + 12, ch, False)
            if not keep or has_skip:
                set_bit(area, SKIP_OFF, ch, keep and chan_skip[ch])
        if has_banks:
            for ch, labels in chan_banks.items():
                for label in labels:
                    set_bit(area, bank_rec(area, bank_slot(area, label)) + 12,
                            ch, True)
        if part is None:
            part = bytearray(b"\xff" * PART_SIZE)
        write_scan_lists(part, area, sl_seq)
    write_partition(img, seq, dst, part)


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
