#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for c62_chirp.py: python3 scripts/test_c62_chirp.py"""

import csv
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c62_chirp as cc  # noqa: E402

OLD_CSV = (
    "# Callsign,F4ABC\n"
    "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,"
    "Mode,Power,OpenMode,Can,Module\n"
    "1,Relais,145.600000,-,0.600000,Tone,88.5,,FM,5.000,FM,,\n"
    "2,M17,433.475000,,0.000000,,,,FM,1.000,M17,3,B\n"
)

ID_CSV = (
    "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,"
    "Mode,Power,OpenMode,Can,Module,Identity\n"
    "1,Relais,145.600000,,0.000000,,,,FM,5.000,FM,,,2\n"
    "3,Simplex,145.500000,,0.000000,,,,FM,5.000,FM,,,\n"
    "4,Club,430.100000,,0.000000,,,,FM,5.000,FM,,,0\n"
)


def write(tmp, name, text):
    path = os.path.join(tmp, name)
    with open(path, "w", newline="") as f:
        f.write(text)
    return path


def read_rows(path):
    with open(path, newline="") as f:
        lines = [l for l in f if not l.startswith("#")]
    return list(csv.DictReader(lines))


def identity_area(labels, default=0, channels=None):
    """Identity area as the firmware writes it."""
    area = bytearray(cc.ID_AREA)
    for i, (label, call) in enumerate(labels):
        rec = bytearray(cc.ID_REC)
        rec[0:len(label)] = label.encode()
        rec[12:12 + len(call)] = call.encode()
        rec[22:26] = b"    "
        rec[26] = 1
        area[i * cc.ID_REC:(i + 1) * cc.ID_REC] = rec
    area[cc.ID_REC * cc.ID_MAX] = default
    area[cc.ID_REC * cc.ID_MAX + 1] = 1
    for i, v in enumerate(channels or []):
        area[cc.ID_TABLE + i] = v
    return area


def v8_partition(img_v4):
    """A version 8 image at the first slot, as current firmware leaves."""
    img = bytearray(img_v4) + bytearray(cc.VERSION_SIZES[8] - len(img_v4))
    struct.pack_into("<H", img, 4, 8)
    part = bytearray(b"\xff" * cc.PART_SIZE)
    hdr = cc.seal(img, 7)
    part[cc.SLOTS_OFF:cc.SLOTS_OFF + cc.HDR_SIZE] = hdr
    part[cc.SLOTS_OFF + cc.HDR_SIZE:
         cc.SLOTS_OFF + cc.HDR_SIZE + len(img)] = img
    return part


class ChirpTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def path(self, name):
        return os.path.join(self.dir, name)

    def test_old_csv_reads_with_default_identity(self):
        cc.cmd_import(write(self.dir, "old.csv", OLD_CSV),
                      self.path("p.bin"), None)
        cc.cmd_export(self.path("p.bin"), self.path("out.csv"))
        rows = read_rows(self.path("out.csv"))
        self.assertEqual([r["Name"] for r in rows], ["Relais", "M17"])
        self.assertEqual([r["Identity"] for r in rows], ["0", "0"])
        self.assertEqual(rows[1]["Module"], "B")
        # No identity column: no identity area, the radio migrates.
        with open(self.path("p.bin"), "rb") as f:
            part = f.read()
        self.assertIsNone(cc.read_identities(part))

    def test_image_written_at_first_slot(self):
        cc.cmd_import(write(self.dir, "old.csv", OLD_CSV),
                      self.path("p.bin"), None)
        with open(self.path("p.bin"), "rb") as f:
            part = f.read()
        self.assertEqual(part[0:16], b"\xff" * 16)
        self.assertIsNotNone(cc.parse_slot(part, cc.SLOTS_OFF))

    def test_legacy_image_at_start_still_reads(self):
        img = cc.blank_image()
        cc.apply_row(img, {"Location": "5", "Name": "Old",
                           "Frequency": "145.500000"})
        part = bytearray(b"\xff" * cc.PART_SIZE)
        part[0:cc.HDR_SIZE] = cc.seal(img, 3)
        part[cc.HDR_SIZE:cc.HDR_SIZE + len(img)] = img
        with open(self.path("legacy.bin"), "wb") as f:
            f.write(part)
        cc.cmd_export(self.path("legacy.bin"), self.path("out.csv"))
        rows = read_rows(self.path("out.csv"))
        self.assertEqual(rows[0]["Location"], "5")
        self.assertEqual(rows[0]["Identity"], "0")

    def test_version_8_dump_round_trip(self):
        img = cc.blank_image()
        cc.apply_row(img, {"Location": "2", "Name": "Rep",
                           "Frequency": "438.500000"})
        part = v8_partition(img)
        cc.write_identities(part, identity_area(
            [("Default", "F4ABC"), ("Club", "F8KXX")],
            channels=[0, 2]), 5)
        with open(self.path("dump.bin"), "wb") as f:
            f.write(part)
        cc.cmd_export(self.path("dump.bin"), self.path("out.csv"))
        with open(self.path("out.csv")) as f:
            text = f.read()
        self.assertIn("# Identity 2,Club,F8KXX", text)
        rows = read_rows(self.path("out.csv"))
        self.assertEqual(rows[0]["Identity"], "2")

        # Import back over the dump: version 8 kept, table kept.
        cc.cmd_import(write(self.dir, "id.csv", ID_CSV),
                      self.path("new.bin"), self.path("dump.bin"))
        with open(self.path("new.bin"), "rb") as f:
            new = f.read()
        self.assertEqual(cc.image_version(cc.best_image(new)), 8)
        seq, area = cc.read_identities(new)
        self.assertEqual(seq, 6)
        self.assertEqual([l for _, l, _ in cc.identity_labels(area)],
                         ["Default", "Club"])
        self.assertEqual(list(area[cc.ID_TABLE:cc.ID_TABLE + 4]),
                         [2, 0, 0, 0])
        cc.cmd_export(self.path("new.bin"), self.path("back.csv"))
        rows = read_rows(self.path("back.csv"))
        self.assertEqual([(r["Location"], r["Identity"]) for r in rows],
                         [("1", "2"), ("3", "0"), ("4", "0")])

    def test_rest_of_dump_kept(self):
        part = v8_partition(cc.blank_image())
        part[0x10000:0x10004] = b"OCJ1"       # contacts journal
        part[0x100:0x104] = b"EEPR"           # EEPROM window
        with open(self.path("dump.bin"), "wb") as f:
            f.write(part)
        cc.cmd_import(write(self.dir, "old.csv", OLD_CSV),
                      self.path("new.bin"), self.path("dump.bin"))
        with open(self.path("new.bin"), "rb") as f:
            new = f.read()
        self.assertEqual(new[0x10000:0x10004], b"OCJ1")
        self.assertEqual(new[0x100:0x104], b"EEPR")

    def test_identity_without_table(self):
        cc.cmd_import(write(self.dir, "id.csv", ID_CSV),
                      self.path("p.bin"), None)
        with open(self.path("p.bin"), "rb") as f:
            part = f.read()
        seq, area = cc.read_identities(part)
        # Channel table only: the radio sets up its identities itself.
        self.assertEqual(area[cc.ID_REC * cc.ID_MAX + 1], 0)
        self.assertEqual(area[cc.ID_TABLE], 2)

    def test_bad_identity(self):
        bad = ID_CSV.replace(",,,2\n", ",,,9\n")
        with self.assertRaises(ValueError):
            cc.cmd_import(write(self.dir, "bad.csv", bad),
                          self.path("p.bin"), None)

    def test_damaged_identity_area_ignored(self):
        part = v8_partition(cc.blank_image())
        cc.write_identities(part, identity_area([("Default", "F4ABC")]), 2)
        part[cc.ID_OFF + cc.HDR_SIZE + 3] ^= 0xFF
        self.assertIsNone(cc.read_identities(part))


if __name__ == "__main__":
    unittest.main()
