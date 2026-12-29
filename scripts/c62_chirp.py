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

Memory channels: 512, in the channel area at 0x78000 (two 4 KiB pages
for each group of 26 channels, c62_chan_area.h). A dump made before it
has its 64 channels in the storage image (and their identities in the
identity area); they are read from there. An import writes the area and
copies channels 1-64 back to the image, for an older firmware.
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
CH_COUNT = 64              # channels of the storage image (legacy)
CH_MAX = 512               # memory channels, in the channel area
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
BANK_MAX = 32
BANK_OLD = 10               # where they always were; 11 to 32 after
BANK_LABEL = 10
BANKS_OFF = RANGES_SIZE
SKIP_OFF = BANKS_OFF + BANK_REC * BANK_OLD
BANKS_FLAGS = SKIP_OFF + 16
SL_AREA_V1 = RANGES_SIZE + BANK_REC * BANK_OLD + 20
# Banks of channels 129-512 and their Skip, appended (scan_ranges_c62.c)
BANK_FIRST = 128
BANK_MORE = (CH_MAX - BANK_FIRST) // 8
MORE_OFF = SL_AREA_V1
MORE_SKIP = MORE_OFF + BANK_MORE * BANK_OLD
# Banks 11 to 32, each with its 512 channels (scan_area_c62.h)
MORE2_OFF = MORE_SKIP + BANK_MORE
BANK_REC2 = 12 + CH_MAX // 8
SL_AREA = MORE2_OFF + BANK_REC2 * (BANK_MAX - BANK_OLD)
# Channel area (c62_chan_area.h): groups of 26 channels, two pages each
CH_AREA_OFF = 0x78000
CH_PER_PAGE = 26
CH_GROUPS = (CH_MAX + CH_PER_PAGE - 1) // CH_PER_PAGE
CH_AREA_SIZE = CH_GROUPS * 2 * PAGE
CH_MAGIC = b"OCH1"
CH_REC = CH_SIZE + 52 + 1          # prefix, digital fields, identity
CH_USED_BYTES = 4
CH_AREA_VERSION = 1
# Working image: the storage image, then from WORK_EXT the 512 channels
# (used flags, identities, prefixes, digital fields). Read from the
# channel area, or from the storage image of an older dump.
WORK_EXT = 0x4000
EXT_USED = WORK_EXT
EXT_ID = EXT_USED + CH_MAX
EXT_CH = EXT_ID + CH_MAX
EXT_DV = EXT_CH + CH_MAX * CH_SIZE
WORK_SIZE = EXT_DV + CH_MAX * 52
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
BW_625 = 2     # FM at 6.25 kHz; 3 is read as wide, as the radio does

TONES = [
    67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8,
    97.4, 100.0, 103.5, 107.2, 110.9, 114.8, 118.8, 123.0, 127.3, 131.8,
    136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9, 171.3,
    173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5,
    206.5, 210.7, 218.1, 225.7, 229.1, 233.6, 241.8, 250.3, 254.1,
]

# DCS codes in the order the radio numbers them (core/fm_tone.c)
DCS_CODES = [
    "023", "025", "026", "031", "032", "036", "043", "047", "051", "053",
    "054", "065", "071", "072", "073", "074", "114", "115", "116", "122",
    "125", "131", "132", "134", "143", "145", "152", "155", "156", "162",
    "165", "172", "174", "205", "212", "223", "225", "226", "243", "244",
    "245", "246", "251", "252", "255", "261", "263", "265", "266", "271",
    "274", "306", "311", "315", "325", "331", "332", "343", "346", "351",
    "356", "364", "365", "371", "411", "412", "413", "423", "431", "432",
    "445", "446", "452", "454", "455", "462", "464", "465", "466", "503",
    "506", "516", "523", "526", "532", "546", "565", "606", "612", "624",
    "627", "631", "632", "654", "662", "664", "703", "712", "723", "731",
    "732", "734", "743", "754",
]
# Bytes of the channel: CTCSS RX and TX, DCS RX and TX (bit 7: inverted),
# then a mark with one bit per side
TONE_CTCSS = 89
TONE_DCS = 91
TONE_FLAGS = 93
DCS_MARK = 0xB4
DCS_MARK_MASK = 0xFC

COLUMNS = [
    "Location", "Name", "Frequency", "Duplex", "Offset", "Tone",
    "rToneFreq", "cToneFreq", "Mode", "Power", "OpenMode", "Can",
    "Module", "Identity", "Skip", "Banks", "Bandwidth", "Roaming", "Gssi",
    "DtcsCode", "DtcsPolarity", "RxDtcsCode", "CrossMode",
]


def used_off(index):
    """Offset of the used flag of a channel in the working image."""
    return EXT_USED + index


def id_off(index):
    """Offset of the identity of a channel in the working image."""
    return EXT_ID + index


def ch_off(index):
    """Offset of the 100-byte channel prefix in the working image."""
    return EXT_CH + index * CH_SIZE


def dv_off(index):
    """Offset of the 52-byte digital fields in the working image."""
    return EXT_DV + index * CH_DV_SIZE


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
        if magic != SL_MAGIC or length < RANGES_SIZE or length > PAGE - HDR_SIZE:
            continue
        if seq in (0, 0xFFFFFFFF):
            continue
        area = bytes(part[off + HDR_SIZE:off + HDR_SIZE + length])
        if crc_ccitt(area) != crc:
            continue
        # A shorter area (older firmware) reads with the rest empty
        area = bytearray(area[:SL_AREA]) + bytearray(max(0, SL_AREA - length))
        if best is None or seq > best[0]:
            best = (seq, area)
    return best


def write_scan_lists(part, area, seq):
    """
    Write the area in page 0, page 1 erased: it is the live one. Banks
    11 to 32 are left out while they are empty, as the radio does: an
    older firmware refuses the longer area.
    """
    if not any(area[MORE2_OFF:]):
        area = area[:MORE2_OFF]
    hdr = SL_MAGIC + struct.pack("<IHHI", seq, len(area), crc_ccitt(area), 0)
    page = bytearray(b"\xff" * PAGE)
    page[0:HDR_SIZE] = hdr
    page[HDR_SIZE:HDR_SIZE + len(area)] = area
    part[SL_OFF:SL_OFF + PAGE] = page
    part[SL_OFF + PAGE:SL_OFF + 2 * PAGE] = b"\xff" * PAGE


def bank_rec(area, slot):
    """Offset of a bank: label, used, roaming, then its channels."""
    if slot < BANK_OLD:
        return BANKS_OFF + slot * BANK_REC
    return MORE2_OFF + (slot - BANK_OLD) * BANK_REC2


def bank_label(area, slot):
    off = bank_rec(area, slot)
    return cstr(bytes(area[off:off + BANK_LABEL]))


def bank_used(area, slot):
    return area[bank_rec(area, slot) + BANK_LABEL] == 1


def bank_bits(slot, ch):
    """(offset of the byte, channel bit) of channel ch in bank slot."""
    if ch < BANK_FIRST or slot >= BANK_OLD:
        return bank_rec(None, slot) + 12 + ch // 8, ch % 8
    ch -= BANK_FIRST
    return MORE_OFF + slot * BANK_MORE + ch // 8, ch % 8


def skip_bits(ch):
    """(offset of the byte, channel bit) of the Skip of channel ch."""
    if ch < BANK_FIRST:
        return SKIP_OFF + ch // 8, ch % 8
    ch -= BANK_FIRST
    return MORE_SKIP + ch // 8, ch % 8


def _put(area, where, on):
    off, bit = where
    if on:
        area[off] |= 1 << bit
    else:
        area[off] &= ~(1 << bit) & 0xFF


def bank_has(area, slot, ch):
    off, bit = bank_bits(slot, ch)
    return bank_used(area, slot) and bool(area[off] & (1 << bit))


def set_bank(area, slot, ch, on):
    _put(area, bank_bits(slot, ch), on)


def set_skip(area, ch, on):
    _put(area, skip_bits(ch), on)


def is_skip(area, ch):
    off, bit = skip_bits(ch)
    return bool(area[off] & (1 << bit))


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
    return "S" if is_skip(area, ch) else ""


# ---------------------------------------------------------- channel area

def group_count(g):
    """Channels in group g (the last one is shorter)."""
    first = g * CH_PER_PAGE
    return max(0, min(CH_PER_PAGE, CH_MAX - first))


def _group_page(part, g, page):
    """(seq, body) of a valid page of group g, or None."""
    off = CH_AREA_OFF + (g * 2 + page) * PAGE
    if off + PAGE > len(part):
        return None
    magic = bytes(part[off:off + 4])
    seq, grp, count, rec, ver, length, crc = struct.unpack_from(
        "<IBBBBHH", part, off + 4)
    n = group_count(g)
    if (magic != CH_MAGIC or seq in (0, 0xFFFFFFFF) or grp != g or
            count != n or rec != CH_REC or ver != CH_AREA_VERSION or
            length != CH_USED_BYTES + n * CH_REC):
        return None
    body = bytes(part[off + HDR_SIZE:off + HDR_SIZE + length])
    if crc_ccitt(body) != crc:
        return None
    return seq, body


def read_chan_area(part):
    """
    (records, sequences) of the channel area: records[i] is the 153-byte
    record of channel i or None. None when group 0 was never written (the
    channels are then still in the storage image).
    """
    recs = [None] * CH_MAX
    seqs = [0] * CH_GROUPS
    group0 = False
    for g in range(CH_GROUPS):
        pages = [p for p in (_group_page(part, g, 0),
                             _group_page(part, g, 1)) if p is not None]
        if not pages:
            continue
        seq, body = max(pages, key=lambda item: item[0])
        seqs[g] = seq
        if g == 0:
            group0 = True
        for i in range(group_count(g)):
            if body[i // 8] & (1 << (i % 8)):
                o = CH_USED_BYTES + i * CH_REC
                recs[g * CH_PER_PAGE + i] = body[o:o + CH_REC]
    if not group0:
        return None
    return recs, seqs


def write_chan_area(part, work, seqs=None):
    """Every group in its first page, the second page erased."""
    for g in range(CH_GROUPS):
        n = group_count(g)
        body = bytearray(CH_USED_BYTES + n * CH_REC)
        for i in range(n):
            ch = g * CH_PER_PAGE + i
            if not work[used_off(ch)]:
                continue
            body[i // 8] |= 1 << (i % 8)
            o = CH_USED_BYTES + i * CH_REC
            body[o:o + CH_SIZE] = work[ch_off(ch):ch_off(ch) + CH_SIZE]
            body[o + CH_SIZE:o + CH_SIZE + CH_DV_SIZE] = \
                work[dv_off(ch):dv_off(ch) + CH_DV_SIZE]
            body[o + CH_REC - 1] = work[id_off(ch)]
        seq = (seqs[g] + 1) if seqs else 1
        if seq >= 0xFFFFFFFF:
            seq = 1
        hdr = CH_MAGIC + struct.pack("<IBBBBHH", seq, g, n, CH_REC,
                                     CH_AREA_VERSION, len(body),
                                     crc_ccitt(body))
        off = CH_AREA_OFF + g * 2 * PAGE
        page = bytearray(b"\xff" * (2 * PAGE))
        page[0:HDR_SIZE] = hdr
        page[HDR_SIZE:HDR_SIZE + len(body)] = body
        part[off:off + 2 * PAGE] = page


def work_image(img, part=None, ids=None):
    """
    Working image of a storage image: the image, then every channel,
    from the channel area of part when it has one, else from the image
    (and the identities from the identity area ids).
    """
    work = bytearray(WORK_SIZE)
    work[:len(img)] = img
    area = read_chan_area(part) if part is not None else None
    if area is not None:
        for i, rec in enumerate(area[0]):
            if rec is None:
                continue
            work[used_off(i)] = 1
            work[ch_off(i):ch_off(i) + CH_SIZE] = rec[:CH_SIZE]
            work[dv_off(i):dv_off(i) + CH_DV_SIZE] = \
                rec[CH_SIZE:CH_SIZE + CH_DV_SIZE]
            work[id_off(i)] = rec[CH_REC - 1]
        return work
    has_dv = len(img) >= CH_DV + CH_COUNT * CH_DV_SIZE
    for i in range(CH_COUNT):
        if not img[CH_USED + i]:
            continue
        work[used_off(i)] = 1
        b = CHANNELS + i * CH_SIZE
        work[ch_off(i):ch_off(i) + CH_SIZE] = img[b:b + CH_SIZE]
        if has_dv:
            d = CH_DV + i * CH_DV_SIZE
            work[dv_off(i):dv_off(i) + CH_DV_SIZE] = img[d:d + CH_DV_SIZE]
        if ids is not None and ids[ID_TABLE + i] <= ID_MAX:
            work[id_off(i)] = ids[ID_TABLE + i]
    return work


def storage_image(work):
    """
    The storage image of a working image, channels 1-64 copied back to
    it so that an older firmware finds them.
    """
    ver = image_version(work)
    size = VERSION_SIZES.get(ver)
    if size is None:
        raise ValueError("unknown storage version %d" % ver)
    img = bytearray(work[:size])
    has_dv = size >= CH_DV + CH_COUNT * CH_DV_SIZE
    for i in range(CH_COUNT):
        img[CH_USED + i] = work[used_off(i)]
        b = CHANNELS + i * CH_SIZE
        img[b:b + CH_SIZE] = work[ch_off(i):ch_off(i) + CH_SIZE]
        if has_dv:
            d = CH_DV + i * CH_DV_SIZE
            img[d:d + CH_DV_SIZE] = work[dv_off(i):dv_off(i) + CH_DV_SIZE]
    return img


def mirror_identities(work, ids):
    """Identities of channels 1-64 in the identity area, for old firmware."""
    for i in range(CH_COUNT):
        ids[ID_TABLE + i] = work[id_off(i)] if work[used_off(i)] else 0


def bank_slot(area, label):
    """Slot of the bank of that label, made when it is new."""
    label = label[:BANK_LABEL]
    for b in range(BANK_MAX):
        if bank_used(area, b) and bank_label(area, b) == label:
            return b
    for b in range(BANK_MAX):
        if not bank_used(area, b):
            off = bank_rec(area, b)
            if b < BANK_OLD:
                area[off:off + BANK_REC] = bytes(BANK_REC)
                more = MORE_OFF + b * BANK_MORE
                area[more:more + BANK_MORE] = bytes(BANK_MORE)
            else:
                area[off:off + BANK_REC2] = bytes(BANK_REC2)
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


def tone_get(buf, base, tx):
    """
    Tone of one side of an FM channel: None, ("Tone", hz) or
    ("DTCS", "023", "N" or "R"), as core/fm_tone.c reads it.
    """
    side = 1 if tx else 0
    ctcss = buf[base + TONE_CTCSS + side]
    # A tone index past the table is no tone
    if ctcss & 1:
        return (("Tone", TONES[ctcss >> 1]) if (ctcss >> 1) < len(TONES)
                else None)
    flags = buf[base + TONE_FLAGS]
    dcs = buf[base + TONE_DCS + side]
    if flags & DCS_MARK_MASK != DCS_MARK or not flags & (1 << side) or \
            (dcs & 0x7F) >= len(DCS_CODES):
        return None
    return ("DTCS", DCS_CODES[dcs & 0x7F], "R" if dcs & 0x80 else "N")


def tone_set(buf, base, tx, tone):
    """Set one side, as fm_tone_set(); the other side is not changed."""
    side = 1 if tx else 0
    if tone is not None and tone[0] == "Tone":
        buf[base + TONE_CTCSS + side] = (tone_index(tone[1]) << 1) | 1
    else:
        buf[base + TONE_CTCSS + side] &= 0xFE
    dcs = tone is not None and tone[0] == "DTCS"
    if buf[base + TONE_FLAGS] & DCS_MARK_MASK != DCS_MARK:
        if not dcs:
            return
        buf[base + TONE_DCS:base + TONE_FLAGS + 1] = bytes([0, 0, DCS_MARK])
    if not dcs:
        buf[base + TONE_FLAGS] &= ~(1 << side) & 0xFF
        return
    buf[base + TONE_DCS + side] = (DCS_CODES.index(tone[1]) |
                                   (0x80 if tone[2] == "R" else 0))
    buf[base + TONE_FLAGS] |= 1 << side


def tone_columns(tx, rx):
    """The tone columns of a CSV row, named as CHIRP's own CSV does."""
    kinds = (tx[0] if tx else "", rx[0] if rx else "")
    cross = ""
    if kinds == ("Tone", "Tone"):
        tone = "TSQL"
    elif kinds == ("Tone", ""):
        tone = "Tone"
    elif kinds == ("", "Tone"):
        tone = "RX"
    elif kinds == ("", ""):
        tone = ""
    elif kinds == ("DTCS", "DTCS") and tx[1] == rx[1]:
        tone = "DTCS"
    else:
        tone = "Cross"
        cross = "%s->%s" % kinds
    return {
        "Tone": tone,
        "rToneFreq": hz_text(tx[1]) if kinds[0] == "Tone" else "",
        "cToneFreq": hz_text(rx[1]) if kinds[1] == "Tone" else "",
        "DtcsCode": tx[1] if kinds[0] == "DTCS" else "",
        "DtcsPolarity": ((tx[2] if kinds[0] == "DTCS" else "N") +
                         (rx[2] if kinds[1] == "DTCS" else "N")
                         if "DTCS" in kinds else ""),
        "RxDtcsCode": rx[1] if kinds[1] == "DTCS" else "",
        "CrossMode": cross,
    }


def row_tones(row):
    """(TX, RX) tones of a CSV row, as tone_get() gives them."""
    def text(key):
        return str(row.get(key) or "").strip()

    mode = text("Tone")
    if mode == "Cross":
        kinds = text("CrossMode").split("->")
        if len(kinds) != 2 or set(kinds) - {"", "Tone", "DTCS"}:
            raise ValueError("unknown CrossMode: %s" % text("CrossMode"))
    else:
        kinds = {"Tone": ("Tone", ""), "TSQL": ("Tone", "Tone"),
                 "RX": ("", "Tone"), "DTCS": ("DTCS", "DTCS")}.get(
                     mode, ("", ""))
    pol = (text("DtcsPolarity").upper() + "NN")[:2]

    def one(kind, hz_key, code, polarity):
        if kind == "Tone":
            hz = float(text(hz_key) or 0)
            return ("Tone", TONES[tone_index(hz)]) if hz > 0 else None
        if kind == "DTCS":
            code = code.zfill(3)
            if code not in DCS_CODES:
                raise ValueError("unknown DCS code: %s" % code)
            return ("DTCS", code, "R" if polarity in "RI" else "N")
        return None

    # CHIRP's DTCS has one code for both sides
    rx_code = text("RxDtcsCode")
    if mode == "DTCS" or not rx_code:
        rx_code = text("DtcsCode")
    return (one(kinds[0], "rToneFreq", text("DtcsCode"), pol[0]),
            one(kinds[1], "cToneFreq", rx_code, pol[1]))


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
    """CSV row of channel index of a working image (ids: unused now)."""
    if img[used_off(index)] == 0:
        return None
    base = ch_off(index)
    mode = img[base]
    flags = img[base + 1]
    bw = flags & 0x3
    module = (flags >> 3) & 0x1F
    power = struct.unpack_from("<I", img, base + 2)[0]
    rx = struct.unpack_from("<I", img, base + 6)[0]
    tx = struct.unpack_from("<I", img, base + 10)[0]
    name = cstr(bytes(img[base + 16:base + 48]))[:16]
    can = img[base + 89] & 0x0F
    open_mode = OPEN_NAME.get(mode, "FM")
    if open_mode == "FM":
        chirp_mode = "NFM" if bw in (BW_NARROW, BW_625) else "FM"
    else:
        chirp_mode = CHIRP_MODE[open_mode]
    duplex = ""
    offset = 0.0
    if rx and tx and tx != rx:
        duplex = "+" if tx > rx else "-"
        offset = abs(tx - rx) / 1_000_000
    tones = tone_columns(
        tone_get(img, base, True) if mode == OP_FM else None,
        tone_get(img, base, False) if mode == OP_FM else None)
    letter = chr(ord("A") + module - 1) if 1 <= module <= 26 else ""
    return {
        "Location": index + 1,
        "Name": name,
        "Frequency": "%.6f" % (rx / 1_000_000),
        "Duplex": duplex,
        "Offset": "%.6f" % offset,
        **tones,
        "Mode": chirp_mode,
        "Power": "%.3f" % (power / 1000.0),
        "OpenMode": open_mode,
        "Can": can if mode == OP_M17 else "",
        "Module": letter if mode == OP_M17 else "",
        "Identity": (img[id_off(index)]
                     if img[id_off(index)] <= ID_MAX else 0),
        "Skip": channel_skip(sl, index),
        "Banks": channel_banks(sl, index),
        # CHIRP has no mode for 6.25 kHz: NFM, and the width here
        "Bandwidth": ("6.25" if open_mode == "FM" and bw == BW_625
                      else ""),
        "Roaming": roam_label(img, index, sl),
        "Gssi": (gssi_get(img, index) or "") if mode == OP_TETRA else "",
    }


# Roaming channel (core/roam_chan.h): the bank it follows, in bytes 14
# and 15 of the record
ROAM_CHAN_MARK = 0xB5
ROAM_CHAN_MODES = (OP_TETRA,)
CHAN_DST_MAGIC = 0xD5


def roam_get(img, index):
    """Slot of the bank channel index follows, -1 for a plain channel."""
    p = ch_off(index)
    if (img[p + 15] != ROAM_CHAN_MARK or not 1 <= img[p + 14] <= BANK_MAX or
            img[p] not in ROAM_CHAN_MODES):
        return -1
    return img[p + 14] - 1


def roam_set(img, index, slot):
    if roam_get(img, index) == slot:
        return
    p = ch_off(index)
    img[p + 14] = 0 if slot < 0 else slot + 1
    img[p + 15] = 0 if slot < 0 else ROAM_CHAN_MARK


def roam_label(img, index, sl):
    slot = roam_get(img, index)
    if slot < 0 or sl is None or not bank_used(sl, slot):
        return ""
    return bank_label(sl, slot)


def chan_dst_prepare(img, index):
    """As core/chan_dst.c: a channel saved before the destinations."""
    dst = ch_off(index) + 48            # the description's first bytes
    mode = img[ch_off(index)]
    if img[dst] == CHAN_DST_MAGIC:
        return
    called = struct.unpack_from("<I", img, dv_off(index) + 48)[0]
    slots = {OPEN_MODES["DMR"]: 4, OPEN_MODES["P25"]: 8,
             OPEN_MODES["DPMR"]: 12}
    for m, off in slots.items():
        value = 1 if mode in slots and m != mode else called & 0xFFFFFF
        if m == OPEN_MODES["P25"] and (value == 0 or called > 0xFFFF):
            value = 1
        struct.pack_into("<I", img, dst + off, value)
    struct.pack_into("<I", img, dst + 16, 0)
    img[dst:dst + 4] = bytes((CHAN_DST_MAGIC, mode, 0, 0))


def gssi_get(img, index):
    """The one group a TETRA channel listens to, 0 for its list."""
    dst = ch_off(index) + 48
    if img[dst] != CHAN_DST_MAGIC:
        return 0
    value = struct.unpack_from("<I", img, dst + 16)[0]
    return value if value <= 0xFFFFFF else 0


def gssi_set(img, index, value):
    if not 0 <= value <= 0xFFFFFF:
        raise ValueError("GSSI is 0-16777215: %s" % value)
    if gssi_get(img, index) == value:
        return
    chan_dst_prepare(img, index)
    struct.pack_into("<I", img, ch_off(index) + 64, value)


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
    """Channel of a CSV row into a working image."""
    loc = int(row.get("Location") or "0")
    if loc < 1 or loc > CH_MAX:
        raise ValueError("location out of 1..%d: %s" % (CH_MAX, loc))
    index = loc - 1
    base = ch_off(index)
    img[base:base + CH_SIZE] = b"\x00" * CH_SIZE
    dv = dv_off(index)
    img[dv:dv + CH_DV_SIZE] = b"\x00" * CH_DV_SIZE
    open_mode = (row.get("OpenMode") or "").strip().upper()
    chirp_mode = (row.get("Mode") or "FM").strip().upper()
    if open_mode == "TETRA":
        open_mode = "T"
    if open_mode in ("", "FM") and chirp_mode == "AM":
        open_mode = "AM"
    mode = OPEN_MODES.get(open_mode, OP_FM)
    bw = BW_NARROW if chirp_mode == "NFM" else BW_WIDE
    # Only with NFM: a row whose mode was changed to FM is wide again
    width = str(row.get("Bandwidth") or "").strip().replace(",", ".")
    if mode == OP_FM and bw == BW_NARROW and width.startswith("6.25"):
        bw = BW_625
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
        tx_tone, rx_tone = row_tones(row)
        # Off: the CTCSS of the row is kept for when it is turned on
        for key, off in (("cToneFreq", 0), ("rToneFreq", 1)):
            hz = float(row[key]) if row.get(key) else 0
            img[base + TONE_CTCSS + off] = tone_index(hz) << 1
        tone_set(img, base, True, tx_tone)
        tone_set(img, base, False, rx_tone)
    elif mode == OP_M17:
        try:
            can = int(row.get("Can") or "0")
        except ValueError:
            can = 0
        can &= 0x0F
        img[base + 89] = can | (can << 4)
    img[base + 98] = 1
    gssi = str(row.get("Gssi") or "").strip()
    if mode == OP_TETRA and gssi:
        gssi_set(img, index, int(gssi))
    img[used_off(index)] = 1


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


def write_partition(img, sequence, path, part=None, chan_seqs=None):
    """
    Image at the first slot, the second slot erased. A working image also
    writes the channel area (chan_seqs: the sequences it had).
    """
    if part is None:
        part = bytearray(b"\xff" * PART_SIZE)
    if len(img) == WORK_SIZE:
        write_chan_area(part, img, chan_seqs)
        img = storage_image(img)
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
    img = work_image(img, part, ids)
    with open(dst, "w", newline="") as out:
        out.write("# Callsign,%s\n" % read_callsign(img))
        # For reading only: identities are edited on the radio.
        if ids is not None:
            for num, label, call in identity_labels(ids):
                out.write("# Identity %d,%s,%s\n" % (num, label, call))
        writer = csv.DictWriter(out, COLUMNS, lineterminator="\n")
        writer.writeheader()
        for i in range(CH_MAX):
            row = channel_row(img, i, ids, sl)
            if row is not None:
                writer.writerow(row)


def cmd_import(csv_path, dst, base):
    part = None
    found = None
    chan_seqs = None
    if base:
        with open(base, "rb") as inp:
            part = partition_bytes(inp.read())
        img = best_image(part)
        if img is None:
            img = blank_image()
        found = read_identities(part)
        area = read_chan_area(part)
        chan_seqs = area[1] if area is not None else None
        seq = 1
    else:
        img = blank_image()
        seq = 1
    lists = read_scan_lists(part) if part is not None else None
    # Every channel comes from the file: start from none
    img = work_image(img)
    img[WORK_EXT:] = bytes(WORK_SIZE - WORK_EXT)
    chan_skip = {}
    chan_banks = {}
    chan_roam = {}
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
        img[id_off(index)] = row_identity(row)
        chan_skip[index] = (row.get("Skip") or "").strip().upper() == "S"
        chan_banks[index] = [b.strip() for b in
                             (row.get("Banks") or "").split(";")
                             if b.strip()]
        roam = (row.get("Roaming") or "").strip()
        if roam and img[ch_off(index)] in ROAM_CHAN_MODES:
            chan_roam[index] = roam

    if part is None:
        part = bytearray(b"\xff" * PART_SIZE)

    # Identities of channels 1-64 also in the identity area, for an older
    # firmware. The table and the VFOs of the dump stay; without one, the
    # radio makes identity 1 from its settings and a channel naming a
    # missing identity uses the default.
    if found is not None:
        id_seq, area = found[0] + 1, found[1]
    else:
        id_seq, area = 1, bytearray(ID_AREA)
    mirror_identities(img, area)
    if found is not None or any(img[id_off(i)] for i in range(CH_COUNT)):
        write_identities(part, area, id_seq)

    # Banks and Skip: from the columns there are, else the dump's. A
    # channel not in the file leaves its banks.
    has_skip = "Skip" in fields
    has_banks = "Banks" in fields
    if lists is not None or has_skip or has_banks or chan_roam:
        sl_seq = lists[0] + 1 if lists is not None else 1
        area = lists[1] if lists is not None else bytearray(SL_AREA)
        area[BANKS_FLAGS] |= 1
        for ch in range(CH_MAX):
            keep = ch in chan_banks
            for b in range(BANK_MAX):
                if not keep or has_banks:
                    set_bank(area, b, ch, False)
            if not keep or has_skip:
                set_skip(area, ch, keep and chan_skip[ch])
        if has_banks:
            for ch, labels in chan_banks.items():
                for label in labels:
                    set_bank(area, bank_slot(area, label), ch, True)
        for ch, label in chan_roam.items():
            roam_set(img, ch, bank_slot(area, label))
        write_scan_lists(part, area, sl_seq)
    write_partition(img, seq, dst, part, chan_seqs)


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
