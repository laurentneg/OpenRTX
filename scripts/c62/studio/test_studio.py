#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Cross-check of C62 Studio (c62core.js) against the Python tools:

  python3 scripts/c62/studio/test_studio.py dump.bin

Runs test_core.js on the dump, then checks that the unchanged seal is
byte for byte the one the CHIRP driver makes, that the CSV export is
c62_chirp.py's, and that Python reads the page's edits back.
"""

import io
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))
import c62_chirp as c  # noqa: E402
import c62_contacts as cdb  # noqa: E402

CONTACTS_CSV = """No.,Radio ID,Callsign,Name,City,State,Country,Remarks,Call Type,Call Alert,Mode
1,208,,France,,,,,Group Call,None,
2,2080001,f4abc,Jérôme Ünïcode,Évry-Courcouronnes,,,,Private Call,Ring,
3,2080002,F4XYZ,Bob,,Bretagne,,,Private Call,None,DMR
4,1234,F1AAA,Nx,,,,,Private Call,None,NXDN
5,,F5ZZZ,Dstar only,,,,,Private Call,None,D-STAR
6,,F5AAA,Dstar too,,,,,Private Call,None,DSTAR
7,2080002,F4XYZ,Bob again,,,,,Private Call,None,
8,9,,Local,,,,,Group Call,None,C4FM
9,,,nothing,,,,,,,
"""

JS_DB = r"""
const fs = require("fs");
const C = require(process.argv[2]);
const r = C.ContactsDb.fromCsv(fs.readFileSync(process.argv[3], "utf8"));
fs.writeFileSync(process.argv[4], r.db.build());
fs.writeFileSync(process.argv[5], r.db.toCsv());
const part = new Uint8Array(fs.readFileSync(process.argv[6]));
const db = C.ContactsDb.fromPartition(part);
fs.writeFileSync(process.argv[7], db.toCsv());
"""


def contacts_check(out):
    """JS build and journal replay against c62_contacts.py."""
    fails = 0
    src = os.path.join(out, "contacts.csv")
    with open(src, "w", encoding="utf-8") as f:
        f.write(CONTACTS_CSV)
    contacts, _w = cdb.read_csv(src)
    py_img = cdb.build_image(contacts)
    # A partition with that image and a journal: one put, one delete
    part = bytearray(b"\xff" * cdb.PART_SIZE)
    part[cdb.IMAGE_OFF:cdb.IMAGE_OFF + len(py_img)] = py_img
    bank = bytearray(b"\xff" * cdb.BANK_SIZE)
    bank[0:16] = cdb.BANK_MAGIC + struct.pack("<I", 3) + b"\x00" * 8
    put = cdb.Contact(3100001, 0, 0, cdb.ascii_text("N0NEW", 8, True),
                      cdb.ascii_text("New", 16), cdb.ascii_text("", 12))
    dele = [x for x in contacts if x.id == 1234][0]
    for k, (op, rec) in enumerate(((cdb.OP_PUT, put), (cdb.OP_DEL, dele))):
        raw = rec.pack()
        e = bytes([0xC5, op]) + struct.pack(
            "<H", cdb.crc_ccitt(bytes([op]) + raw)) + raw + b"\x00\x00"
        bank[16 + 48 * k:16 + 48 * (k + 1)] = e
    part[cdb.JOURNAL_OFF:cdb.JOURNAL_OFF + cdb.BANK_SIZE] = bank
    pfile = os.path.join(out, "cpart.bin")
    with open(pfile, "wb") as f:
        f.write(part)
    js = os.path.join(out, "db.js")
    with open(js, "w") as f:
        f.write(JS_DB)
    subprocess.run(["node", js, os.path.join(HERE, "c62core.js"), src,
                    os.path.join(out, "js_db.bin"),
                    os.path.join(out, "js_db.csv"), pfile,
                    os.path.join(out, "js_journal.csv")], check=True)
    with open(os.path.join(out, "js_db.bin"), "rb") as f:
        if f.read() != py_img:
            print("FAIL contacts image differs from c62_contacts.py")
            fails += 1
        else:
            print("ok   contacts image is c62_contacts.py's (%d)" %
                  len(contacts))
    buf = io.StringIO()
    cdb.write_csv(contacts, buf)
    with open(os.path.join(out, "js_db.csv"), newline="") as f:
        if f.read() != buf.getvalue():
            print("FAIL contacts CSV differs")
            fails += 1
        else:
            print("ok   contacts CSV export is c62_contacts.py's")
    j, img = cdb.split_input(bytes(part))
    merged = cdb.apply_journal(cdb.parse_image(img), cdb.parse_journal(j))
    buf = io.StringIO()
    cdb.write_csv(merged, buf)
    with open(os.path.join(out, "js_journal.csv"), newline="") as f:
        if f.read() != buf.getvalue():
            print("FAIL journal replay differs")
            fails += 1
        else:
            print("ok   journal replayed as c62_contacts.py does")
    return fails


def python_seal(part):
    """What the CHIRP driver uploads for an unchanged codeplug."""
    part = bytearray(part)
    img = c.best_image(part)
    seq = 1
    for off in (c.SLOTS_OFF, c.SLOTS_OFF + c.SLOT_SPAN):
        slot = c.parse_slot(part, off)
        if slot:
            seq = max(seq, slot[0] + 1)
    found = c.read_identities(part)
    ids = found[1] if found else None
    area = c.read_chan_area(part)
    work = c.work_image(img, part, ids)
    if found:
        c.mirror_identities(work, ids)
        c.write_identities(part, ids, found[0] + 1)
    lists = c.read_scan_lists(part)
    if lists:
        c.write_scan_lists(part, lists[1], lists[0] + 1)
    c.write_chan_area(part, work, area[1] if area else None)
    img = c.storage_image(work)
    hdr = c.seal(img, seq)
    part[c.SLOTS_OFF:c.SLOTS_END] = b"\xff" * (c.SLOTS_END - c.SLOTS_OFF)
    part[c.SLOTS_OFF:c.SLOTS_OFF + c.HDR_SIZE] = hdr
    part[c.SLOTS_OFF + c.HDR_SIZE:c.SLOTS_OFF + c.HDR_SIZE + len(img)] = img
    return bytes(part)


def main():
    dump = sys.argv[1]
    fails = 0
    with tempfile.TemporaryDirectory() as out:
        subprocess.run(["node", os.path.join(HERE, "test_core.js"), dump,
                        out], check=True)
        with open(dump, "rb") as inp:
            part = c.partition_bytes(inp.read())
        with open(os.path.join(out, "js_seal.bin"), "rb") as inp:
            js_seal = inp.read()
        if js_seal != python_seal(part):
            print("FAIL seal differs from Python")
            fails += 1
        else:
            print("ok   seal is byte for byte Python's")
        py_csv = os.path.join(out, "py.csv")
        c.cmd_export(dump, py_csv)
        with open(py_csv) as a, open(os.path.join(out, "js.csv")) as b:
            if a.read() != b.read():
                print("FAIL CSV export differs from c62_chirp.py")
                fails += 1
            else:
                print("ok   CSV export is c62_chirp.py's")
        edit = os.path.join(out, "js_edit.bin")
        edit_csv = os.path.join(out, "py_edit.csv")
        c.cmd_export(edit, edit_csv)
        with open(edit_csv) as a, open(os.path.join(out, "js_edit.csv")) as b:
            if a.read() != b.read():
                print("FAIL Python reads the page's edits differently")
                fails += 1
            else:
                print("ok   Python reads the page's edits (ids, banks)")
        fails += contacts_check(out)
    print("all passed" if not fails else "%d FAILED" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
