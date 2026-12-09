#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for c62_contacts.py: python3 scripts/test_c62_contacts.py"""

import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c62_contacts as cc  # noqa: E402

ANYTONE = (
    '"No.","Radio ID","Callsign","Name","City","State","Country",'
    '"Remarks","Call Type","Call Alert"\r\n'
    '"1","2081234","F4ABC","Jérôme","Toulouse","Occitanie","France",'
    '"","Private Call","None"\r\n'
    '"2","208","FRANCE","France TG","","","","","Group Call","None"\r\n'
    '"3","3100001","w1aw","Hiram Percy Maxim Memorial","Newington",'
    '"CT","United States","","Private Call","Ring"\r\n'
)

MIXED = (
    "Radio ID,Callsign,Name,City,Call Type,Mode\n"
    "2081234,F4ABC,Jerome,Toulouse,Private Call,\n"
    ",F4ABC,Jerome,Toulouse,,DSTAR\n"
    "12345,F4ABC,Jerome,Toulouse,,NXDN\n"
    ",F4XYZ,Anne,Lyon,,YSF\n"
    "99,,No call,,,dPMR\n"
    "1,F1AAA,Bad,,,P25\n"
)


def write(tmp, name, text, encoding="utf-8"):
    path = os.path.join(tmp, name)
    with open(path, "w", encoding=encoding, newline="") as f:
        f.write(text)
    return path


def journal_bank(gen, ops):
    bank = bytearray(b"\xff" * cc.BANK_SIZE)
    bank[0:16] = cc.BANK_MAGIC + struct.pack("<I", gen) + b"\xff" * 8
    off = cc.BANK_HDR
    for op, c in ops:
        rec = c.pack()
        crc = cc.crc_ccitt(bytes([op]) + rec)
        bank[off:off + cc.ENTRY_SIZE] = (bytes([cc.ENTRY_MAGIC, op]) +
                                         struct.pack("<H", crc) + rec +
                                         b"\xff\xff")
        off += cc.ENTRY_SIZE
    return bytes(bank)


class ContactsTest(unittest.TestCase):

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()

    def tearDown(self):
        self.tmp.cleanup()

    def test_anytone_csv(self):
        path = write(self.tmp.name, "a.csv", ANYTONE)
        contacts, warnings = cc.read_csv(path)
        self.assertEqual(warnings, [])
        by_id = {c.id: c for c in contacts}
        self.assertEqual(by_id[2081234].name.rstrip(b"\0"), b"Jerome")
        self.assertEqual(by_id[2081234].city.rstrip(b"\0"), b"Toulouse")
        self.assertEqual(by_id[208].flags, cc.REC_GROUP)
        self.assertEqual(by_id[3100001].call.rstrip(b"\0"), b"W1AW")
        self.assertEqual(by_id[3100001].flags, cc.REC_ALERT)
        self.assertEqual(by_id[3100001].name, b"Hiram Percy Maxi")
        self.assertTrue(all(c.mode == 0 for c in contacts))

    def test_latin1_csv(self):
        path = write(self.tmp.name, "l.csv", ANYTONE, encoding="cp1252")
        contacts, _ = cc.read_csv(path)
        self.assertIn(b"Jerome", [c.name.rstrip(b"\0") for c in contacts])

    def test_mode_column(self):
        path = write(self.tmp.name, "m.csv", MIXED)
        contacts, warnings = cc.read_csv(path)
        self.assertEqual(len(contacts), 5)
        self.assertEqual(len(warnings), 1)
        self.assertIn("P25", warnings[0])
        modes = sorted(cc.MODES[c.mode] for c in contacts)
        self.assertEqual(modes, ["DMR", "DPMR", "DSTAR", "NXDN", "YSF"])

    def test_image_sorted_and_indexed(self):
        path = write(self.tmp.name, "m.csv", MIXED)
        contacts, _ = cc.read_csv(path)
        image = cc.build_image(contacts)
        (magic, ver, size, count, rec_off, idx_off, flags, _, _,
         _) = struct.unpack_from("<4sHHIIIHHII", image)
        self.assertEqual((magic, ver, size, count), (b"OCDB", 1, 42, 5))
        self.assertEqual(rec_off, 32)
        self.assertEqual(idx_off, 32 + 5 * 42)
        self.assertEqual(len(image), idx_off + 10)
        recs = cc.parse_image(image)
        keys = [(c.mode, c.id, c.call) for c in recs]
        self.assertEqual(keys, sorted(keys))
        idx = struct.unpack_from("<5H", image, idx_off)
        calls = [recs[i].call for i in idx]
        self.assertEqual(calls, sorted(calls))
        self.assertEqual(recs[idx[0]].call.rstrip(b"\0"), b"")

    def test_duplicates_keep_last(self):
        text = ("Radio ID,Callsign,Name\n"
                "2081234,F4ABC,Old\n2081234,F4ABC,New\n")
        contacts, warnings = cc.read_csv(write(self.tmp.name, "d.csv",
                                               text))
        self.assertEqual(len(contacts), 1)
        self.assertEqual(contacts[0].name.rstrip(b"\0"), b"New")
        self.assertEqual(len(warnings), 1)

    def test_crc_detects_damage(self):
        contacts, _ = cc.read_csv(write(self.tmp.name, "a.csv", ANYTONE))
        image = bytearray(cc.build_image(contacts))
        image[40] ^= 1
        with self.assertRaises(ValueError):
            cc.parse_image(bytes(image))

    def test_build_and_export_with_journal(self):
        csv_in = write(self.tmp.name, "a.csv", ANYTONE)
        out = os.path.join(self.tmp.name, "contacts.bin")
        self.assertEqual(cc.main(["build", csv_in, out]), 0)
        with open(out, "rb") as f:
            blob = bytearray(f.read())
        self.assertEqual(blob[:cc.JOURNAL_SIZE],
                         b"\xff" * cc.JOURNAL_SIZE)
        self.assertEqual(blob[cc.JOURNAL_SIZE:][:4], b"OCDB")

        # What the radio journals: a stale bank, then a newer one that
        # adds a contact, renames one and deletes another.
        added = cc.Contact(2087777, 0, 0, b"F4NEW\0\0\0",
                           cc.ascii_text("Paul", 16),
                           cc.ascii_text("Nice", 12))
        renamed = cc.Contact(208, 0, cc.REC_GROUP, b"FRANCE\0\0",
                             cc.ascii_text("France", 16), b"\0" * 12)
        gone = cc.Contact(3100001, 0, 0, b"\0" * 8, b"\0" * 16,
                          b"\0" * 12)
        old = journal_bank(3, [(cc.OP_DEL, renamed)])
        new = journal_bank(4, [(cc.OP_PUT, added), (cc.OP_PUT, renamed),
                               (cc.OP_DEL, gone)])
        blob[0:cc.BANK_SIZE] = new
        blob[cc.BANK_SIZE:2 * cc.BANK_SIZE] = old

        part = bytearray(b"\xff" * cc.PART_SIZE)
        part[cc.JOURNAL_OFF:cc.JOURNAL_OFF + len(blob)] = blob
        dump = os.path.join(self.tmp.name, "storage.bin")
        with open(dump, "wb") as f:
            f.write(part)
        csv_out = os.path.join(self.tmp.name, "out.csv")
        self.assertEqual(cc.main(["export", dump, csv_out]), 0)
        with open(csv_out, encoding="utf-8") as f:
            lines = f.read().splitlines()
        self.assertEqual(lines[0].split(",")[:3],
                         ["No.", "Radio ID", "Callsign"])
        body = "\n".join(lines[1:])
        self.assertIn("2087777,F4NEW,Paul,Nice", body)
        self.assertIn("208,FRANCE,France,", body)
        self.assertNotIn("W1AW", body)
        self.assertEqual(len(lines), 4)

        # The exported CSV builds the same contacts again.
        contacts, warnings = cc.read_csv(csv_out)
        self.assertEqual(warnings, [])
        self.assertEqual(len(contacts), 3)

    def test_keep_journal_writes_image_only(self):
        csv_in = write(self.tmp.name, "a.csv", ANYTONE)
        out = os.path.join(self.tmp.name, "img.bin")
        self.assertEqual(cc.main(["build", "--keep-journal", csv_in, out]),
                         0)
        with open(out, "rb") as f:
            self.assertEqual(f.read(4), b"OCDB")

    def test_too_many_contacts(self):
        n = cc.capacity() + 1
        lines = ["Radio ID,Callsign,Name"]
        lines += ["%d,C%d,N" % (i + 1, i) for i in range(n)]
        csv_in = write(self.tmp.name, "big.csv", "\n".join(lines))
        out = os.path.join(self.tmp.name, "big.bin")
        self.assertEqual(cc.main(["build", csv_in, out]), 1)
        self.assertFalse(os.path.exists(out))

    def test_capacity(self):
        self.assertEqual(cc.IMAGE_MAX, 573440)
        self.assertEqual(cc.capacity(), 13032)
        self.assertEqual(cc.capacity(index=False), 13652)


if __name__ == "__main__":
    unittest.main()
