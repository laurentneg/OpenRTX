#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build and read the C62 contacts database.

`build` turns an AnyTone "Digital Contact List" CSV into the image the
firmware looks names up in. An optional Mode column (DMR, NXDN, dPMR,
YSF, DSTAR, M17, TETRA) puts contacts of other modes in the same file;
rows without it are DMR.

The output is written at 0x2C0000: 16 KiB of erased journal, which
drops the edits made on the radio, then the image at 0x2C4000. With
--keep-journal the output is only the image, written at 0x2C4000.

Live transfer (radio ON, Menu > Apps > PC link): pass `-p COMx` /
`-p /dev/ttyUSB0` to `build` or `export` instead of using cskburn.

`export` reads the image back from a flash dump, the storage partition,
a built file, or the radio over PC link, applies the edits the radio
journalled, and writes the same CSV columns.

Image layout, little endian:
  header  32 bytes: "OCDB", version u16, record size u16, count u32,
          records offset u32, index offset u32, flags u16, spare u16,
          CRC-32 of everything after the header u32, spare u32
  records count x 42 bytes, sorted by (mode, id, callsign):
          id u32, mode u8, flags u8, callsign 8, name 16, city 12
  index   count x u16, record numbers sorted by (callsign, mode, id)

Journal, two banks of 8 KiB at 0x2C0000 and 0x2C2000:
  bank header 16 bytes: "OCJ1", generation u32, 8 spare bytes
  entries 48 bytes: 0xC5, op (1 put, 2 delete), CRC-CCITT u16 of the
          op and the record, the 42-byte record, 2 spare bytes
The bank with the higher generation is live.
"""

import argparse
import csv
import io
import struct
import sys
import unicodedata
import zlib

PART_OFF = 0x2B0000
PART_SIZE = 0xA0000
JOURNAL_OFF = 0x10000
JOURNAL_SIZE = 0x4000
BANK_SIZE = 0x2000
IMAGE_OFF = 0x14000
CHAN_AREA_OFF = 0x78000      # the 512 channels from there (c62_chan_area.h)
IMAGE_MAX = CHAN_AREA_OFF - IMAGE_OFF

MAGIC = b"OCDB"
VERSION = 1
HDR_SIZE = 32
REC_SIZE = 42
CALL_LEN = 8
NAME_LEN = 16
CITY_LEN = 12
FLAG_INDEX = 0x0001

REC_GROUP = 0x01
REC_ALERT = 0x02

BANK_MAGIC = b"OCJ1"
BANK_HDR = 16
ENTRY_SIZE = 48
ENTRY_MAGIC = 0xC5
OP_PUT = 1
OP_DEL = 2

MODES = ["DMR", "NXDN", "DPMR", "YSF", "DSTAR", "M17", "TETRA"]
MODE_ALIASES = {"D-STAR": "DSTAR", "DSTAR": "DSTAR", "C4FM": "YSF"}

COLUMNS = [
    "No.", "Radio ID", "Callsign", "Name", "City", "State", "Country",
    "Remarks", "Call Type", "Call Alert", "Mode",
]


def crc_ccitt(data):
    crc = 0
    for byte in data:
        x = ((crc >> 8) ^ byte) & 0xFFFF
        x ^= x >> 4
        crc = ((crc << 8) ^ (x << 12) ^ (x << 5) ^ x) & 0xFFFF
    return crc


def ascii_text(text, size, upper=False):
    """Fold accents away and fit the text in a fixed field."""
    text = unicodedata.normalize("NFKD", text or "")
    text = "".join(c for c in text if 0x20 <= ord(c) < 0x7F).strip()
    if upper:
        text = text.upper()
    raw = text.encode("ascii")[:size]
    return raw + b"\x00" * (size - len(raw))


def field_text(raw):
    return raw.split(b"\x00", 1)[0].decode("ascii", "replace")


def parse_mode(text):
    text = (text or "").strip().upper()
    if not text:
        return 0
    text = MODE_ALIASES.get(text, text)
    if text not in MODES:
        raise ValueError("unknown mode '%s'" % text)
    return MODES.index(text)


class Contact:
    __slots__ = ("id", "mode", "flags", "call", "name", "city")

    def __init__(self, id, mode, flags, call, name, city):
        self.id = id
        self.mode = mode
        self.flags = flags
        self.call = call
        self.name = name
        self.city = city

    def pack(self):
        return struct.pack("<IBB8s16s12s", self.id, self.mode, self.flags,
                           self.call, self.name, self.city)

    @classmethod
    def unpack(cls, raw):
        return cls(*struct.unpack("<IBB8s16s12s", raw))

    def key(self):
        if self.id:
            return (self.mode, self.id, b"")
        return (self.mode, 0, self.call)

    def sort_key(self):
        return (self.mode, self.id, self.call)


def read_csv(path):
    with open(path, "rb") as f:
        blob = f.read()
    try:
        text = blob.decode("utf-8-sig")
    except UnicodeDecodeError:
        text = blob.decode("cp1252")
    rows = csv.DictReader(io.StringIO(text))
    if rows.fieldnames is None:
        raise ValueError("empty CSV")
    rows.fieldnames = [n.strip() for n in rows.fieldnames]
    for need in ("Radio ID", "Callsign"):
        if need not in rows.fieldnames:
            raise ValueError("missing column '%s'" % need)

    contacts = {}
    warnings = []
    for line, row in enumerate(rows, start=2):
        row = {k: (v or "").strip() for k, v in row.items() if k}
        try:
            mode = parse_mode(row.get("Mode"))
            rid = row.get("Radio ID", "")
            rid = int(rid) if rid else 0
        except ValueError as e:
            warnings.append("line %d: %s, skipped" % (line, e))
            continue
        if rid < 0 or rid > 0xFFFFFFFF:
            warnings.append("line %d: ID out of range, skipped" % line)
            continue
        call = ascii_text(row.get("Callsign"), CALL_LEN, upper=True)
        if rid == 0 and not call.strip(b"\x00"):
            warnings.append("line %d: no ID and no callsign, skipped" % line)
            continue
        flags = 0
        if row.get("Call Type", "").lower().startswith("group"):
            flags |= REC_GROUP
        alert = row.get("Call Alert", "").lower()
        if alert and alert != "none":
            flags |= REC_ALERT
        city = row.get("City") or row.get("State") or row.get("Country")
        c = Contact(rid, mode, flags, call,
                    ascii_text(row.get("Name"), NAME_LEN),
                    ascii_text(city, CITY_LEN))
        if c.key() in contacts:
            warnings.append("line %d: %s %s again, kept the last one"
                            % (line, MODES[mode], rid or field_text(call)))
        contacts[c.key()] = c
    return list(contacts.values()), warnings


def build_image(contacts, index=True):
    recs = sorted(contacts, key=Contact.sort_key)
    count = len(recs)
    if index and count > 0xFFFF:
        raise ValueError("the callsign index holds at most 65535 contacts")
    body = bytearray()
    for c in recs:
        body += c.pack()
    idx_off = 0
    flags = 0
    if index:
        idx_off = HDR_SIZE + len(body)
        order = sorted(range(count),
                       key=lambda i: (recs[i].call, recs[i].mode, recs[i].id))
        for i in order:
            body += struct.pack("<H", i)
        flags |= FLAG_INDEX
    hdr = struct.pack("<4sHHIIIHHII", MAGIC, VERSION, REC_SIZE, count,
                      HDR_SIZE, idx_off, flags, 0, zlib.crc32(body), 0)
    return hdr + bytes(body)


def parse_image(blob):
    if len(blob) < HDR_SIZE:
        raise ValueError("image too short")
    (magic, version, rec_size, count, rec_off, idx_off, flags, _,
     crc, _) = struct.unpack_from("<4sHHIIIHHII", blob)
    if magic != MAGIC:
        raise ValueError("no contacts image (bad magic)")
    if version != VERSION or rec_size != REC_SIZE:
        raise ValueError("image version %d, record size %d not supported"
                         % (version, rec_size))
    end = rec_off + count * REC_SIZE
    if flags & FLAG_INDEX:
        end = idx_off + count * 2
    if end > len(blob):
        raise ValueError("image truncated")
    if zlib.crc32(blob[HDR_SIZE:end]) != crc:
        raise ValueError("image CRC mismatch")
    return [Contact.unpack(blob[rec_off + i * REC_SIZE:
                                rec_off + (i + 1) * REC_SIZE])
            for i in range(count)]


def parse_journal(blob):
    """Return the live bank's operations, oldest first."""
    best = None
    for b in range(JOURNAL_SIZE // BANK_SIZE):
        bank = blob[b * BANK_SIZE:(b + 1) * BANK_SIZE]
        if len(bank) < BANK_SIZE or bank[:4] != BANK_MAGIC:
            continue
        gen = struct.unpack_from("<I", bank, 4)[0]
        if best is None or gen > best[0]:
            best = (gen, bank)
    ops = []
    if best is None:
        return ops
    bank = best[1]
    for off in range(BANK_HDR, BANK_SIZE - ENTRY_SIZE + 1, ENTRY_SIZE):
        e = bank[off:off + ENTRY_SIZE]
        if e[0] != ENTRY_MAGIC:
            break
        op = e[1]
        rec = e[4:4 + REC_SIZE]
        if struct.unpack_from("<H", e, 2)[0] != crc_ccitt(bytes([op]) + rec):
            continue
        if op in (OP_PUT, OP_DEL):
            ops.append((op, Contact.unpack(rec)))
    return ops


def apply_journal(contacts, ops):
    table = {c.key(): c for c in contacts}
    for op, c in ops:
        if op == OP_PUT:
            table[c.key()] = c
        else:
            table.pop(c.key(), None)
    return list(table.values())


def split_input(blob):
    """Find the journal and image in a dump, a partition or an image."""
    if blob[:4] == MAGIC:
        return b"", blob
    if len(blob) >= PART_OFF + PART_SIZE:
        blob = blob[PART_OFF:PART_OFF + PART_SIZE]
    if len(blob) >= JOURNAL_OFF + JOURNAL_SIZE and \
            blob[JOURNAL_OFF + JOURNAL_SIZE:][:4] == MAGIC:
        return (blob[JOURNAL_OFF:JOURNAL_OFF + JOURNAL_SIZE],
                blob[JOURNAL_OFF + JOURNAL_SIZE:])
    if blob[JOURNAL_SIZE:][:4] == MAGIC:
        return blob[:JOURNAL_SIZE], blob[JOURNAL_SIZE:]
    raise ValueError("no contacts image found")


def write_csv(contacts, out):
    w = csv.writer(out, lineterminator="\r\n")
    w.writerow(COLUMNS)
    recs = sorted(contacts, key=Contact.sort_key)
    for n, c in enumerate(recs, start=1):
        w.writerow([
            n, c.id or "", field_text(c.call), field_text(c.name),
            field_text(c.city), "", "", "",
            "Group Call" if c.flags & REC_GROUP else "Private Call",
            "Ring" if c.flags & REC_ALERT else "None", MODES[c.mode]
            if c.mode < len(MODES) else str(c.mode),
        ])


def capacity(index=True):
    per = REC_SIZE + (2 if index else 0)
    return (IMAGE_MAX - HDR_SIZE) // per


def _bar(cur, total):
    pct = 100.0 * cur / total if total else 0
    sys.stderr.write("\r  %6.1f%%  (%u / %u)" % (pct, cur, total))
    sys.stderr.flush()
    if cur >= total:
        sys.stderr.write("\n")


def _ocpl(port, baud=115200):
    # Same directory as this script
    import os
    scripts = os.path.dirname(os.path.abspath(__file__))
    if scripts not in sys.path:
        sys.path.insert(0, scripts)
    import c62_codeplug as ocpl
    link = ocpl.Ocpl(port, baud)
    link.hello()
    return link


def cmd_build(args):
    contacts, warnings = read_csv(args.csv)
    for w in warnings:
        print("warning: " + w, file=sys.stderr)
    image = build_image(contacts, index=not args.no_index)
    if len(image) > IMAGE_MAX:
        print("error: %d contacts need %d bytes, the radio has room for "
              "%d (about %d contacts)"
              % (len(contacts), len(image), IMAGE_MAX,
                 capacity(not args.no_index)), file=sys.stderr)
        return 1
    part_off = IMAGE_OFF
    if not args.keep_journal:
        image = b"\xff" * JOURNAL_SIZE + image
        part_off = JOURNAL_OFF
    flash_addr = PART_OFF + part_off

    if args.port:
        link = _ocpl(args.port, args.baud)
        try:
            print("PC link: writing %d bytes at partition+0x%X"
                  % (len(image), part_off), file=sys.stderr)
            link.write_range(part_off, image, _bar, commit=True)
            print("%d contacts written; radio reboots" % len(contacts))
        finally:
            link.close()
        if args.out:
            with open(args.out, "wb") as f:
                f.write(image)
        return 0

    if not args.out:
        print("error: give an output file, or -p PORT for PC link",
              file=sys.stderr)
        return 1
    with open(args.out, "wb") as f:
        f.write(image)
    print("%d contacts, %d bytes, write at 0x%X:" % (len(contacts),
                                                    len(image), flash_addr))
    print("  # PC link (radio: Menu > Apps > PC link):")
    print("  python3 scripts/c62_contacts.py build %s -p /dev/ttyUSB0"
          % args.csv)
    print("  # or burn mode:")
    print("  cskburn -s /dev/ttyUSB0 -C 6 -b 115200 -v 0x%x %s"
          % (flash_addr, args.out))
    return 0


def cmd_export(args):
    if args.port:
        if len(args.paths) != 1:
            print("error: export -p PORT CSV", file=sys.stderr)
            return 1
        csv_path = args.paths[0]
        link = _ocpl(args.port, args.baud)
        try:
            print("PC link: reading contacts area", file=sys.stderr)
            # Journal + image only (not the whole 640 KiB)
            blob = link.read_range(JOURNAL_OFF, PART_SIZE - JOURNAL_OFF,
                                   _bar)
            # Pad so split_input sees a storage-partition layout
            blob = (b"\xff" * JOURNAL_OFF) + blob
        finally:
            link.close()
    else:
        if len(args.paths) != 2:
            print("error: export IMAGE CSV, or export -p PORT CSV",
                  file=sys.stderr)
            return 1
        image_path, csv_path = args.paths
        with open(image_path, "rb") as f:
            blob = f.read()

    journal, image = split_input(blob)
    contacts = parse_image(image)
    ops = parse_journal(journal) if journal else []
    contacts = apply_journal(contacts, ops)
    if csv_path == "-":
        write_csv(contacts, sys.stdout)
    else:
        with open(csv_path, "w", newline="", encoding="utf-8") as f:
            write_csv(contacts, f)
    print("%d contacts, %d edits from the radio" % (len(contacts),
                                                   len(ops)),
          file=sys.stderr)
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build", help="CSV to contacts image / radio")
    b.add_argument("csv")
    b.add_argument("out", nargs="?", default=None,
                   help="output .bin (optional with -p)")
    b.add_argument("-p", "--port",
                   help="PC link serial port (radio: Apps > PC link)")
    b.add_argument("-b", "--baud", type=int, default=115200)
    b.add_argument("--keep-journal", action="store_true",
                   help="write only the image, keep the radio's edits")
    b.add_argument("--no-index", action="store_true",
                   help="leave out the callsign index (no callsign search)")
    e = sub.add_parser("export",
                       help="IMAGE CSV, or -p PORT CSV (PC link)")
    e.add_argument("paths", nargs="+",
                   help="IMAGE CSV, or CSV alone with -p")
    e.add_argument("-p", "--port",
                   help="PC link serial port (radio: Apps > PC link)")
    e.add_argument("-b", "--baud", type=int, default=115200)
    args = p.parse_args(argv)
    try:
        return cmd_build(args) if args.cmd == "build" else cmd_export(args)
    except (OSError, ValueError, TimeoutError, ImportError) as err:
        print("error: %s" % err, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
