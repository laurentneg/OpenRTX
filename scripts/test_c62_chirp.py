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


def legacy_row(img, row):
    """A channel in a storage image as an older firmware wrote it."""
    work = cc.work_image(img)
    cc.apply_row(work, row)
    return cc.storage_image(work)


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
        img = legacy_row(cc.blank_image(),
                         {"Location": "5", "Name": "Old",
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
        img = legacy_row(cc.blank_image(),
                         {"Location": "2", "Name": "Rep",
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


    def test_fm_bandwidths(self):
        rows = [("1", "FM", ""), ("2", "NFM", ""), ("3", "NFM", "6.25"),
                ("4", "FM", "6.25"), ("5", "NFM", "6,25 kHz")]
        text = "Location,Name,Frequency,Mode,Power,OpenMode,Bandwidth\n" + \
            "".join('%s,C,145.500000,%s,0.500,FM,"%s"\n' % r for r in rows)
        cc.cmd_import(write(self.dir, "bw.csv", text),
                      self.path("p.bin"), None)
        with open(self.path("p.bin"), "rb") as f:
            img = cc.best_image(f.read())
        base = [cc.CHANNELS + i * cc.CH_SIZE for i in range(5)]
        self.assertEqual([img[b + 1] & 3 for b in base], [1, 0, 2, 1, 2])
        self.assertEqual(struct.unpack_from("<I", img, base[0] + 2)[0], 500)
        cc.cmd_export(self.path("p.bin"), self.path("out.csv"))
        out = read_rows(self.path("out.csv"))
        self.assertEqual([(r["Mode"], r["Bandwidth"]) for r in out],
                         [("FM", ""), ("NFM", ""), ("NFM", "6.25"),
                          ("FM", ""), ("NFM", "6.25")])

    def test_512_channels_in_the_area(self):
        rows = "".join("%d,C%d,%.6f,,0.000000,,,,FM,1.000,FM,,,%d,%s,%s\n" %
                       (n, n, 144 + n / 1000.0, n % 3,
                        "S" if n == 300 else "",
                        "Haut" if n > 128 else "Bas")
                       for n in (1, 64, 65, 129, 300, 512))
        text = ("Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,"
                "cToneFreq,Mode,Power,OpenMode,Can,Module,Identity,Skip,"
                "Banks\n" + rows)
        cc.cmd_import(write(self.dir, "big.csv", text),
                      self.path("p.bin"), None)
        with open(self.path("p.bin"), "rb") as f:
            part = f.read()
        recs, seqs = cc.read_chan_area(part)
        self.assertEqual(sum(r is not None for r in recs), 6)
        self.assertEqual(seqs, [1] * cc.CH_GROUPS)
        # Channels 1-64 also in the image, for an older firmware
        img = cc.best_image(part)
        self.assertEqual(img[cc.CH_USED], 1)
        self.assertEqual(img[cc.CH_USED + 63], 1)
        self.assertEqual(sum(img[cc.CH_USED:cc.CH_USED + 64]), 2)
        cc.cmd_export(self.path("p.bin"), self.path("out.csv"))
        out = read_rows(self.path("out.csv"))
        self.assertEqual([r["Location"] for r in out],
                         ["1", "64", "65", "129", "300", "512"])
        self.assertEqual([r["Identity"] for r in out],
                         ["1", "1", "2", "0", "0", "2"])
        self.assertEqual(out[4]["Skip"], "S")
        self.assertEqual([r["Banks"] for r in out],
                         ["Bas", "Bas", "Bas", "Haut", "Haut", "Haut"])
        self.assertEqual(out[5]["Frequency"], "144.512000")

        # Again over that dump: sequences go up
        cc.cmd_import(self.path("out.csv"), self.path("p2.bin"),
                      self.path("p.bin"))
        with open(self.path("p2.bin"), "rb") as f:
            recs2, seqs2 = cc.read_chan_area(f.read())
        self.assertEqual(seqs2, [2] * cc.CH_GROUPS)
        self.assertEqual(recs2, recs)

    def test_32_banks_roaming_gssi(self):
        head = ("Location,Name,Frequency,Duplex,Offset,Mode,Power,OpenMode,"
                "Banks,Roaming,Gssi\n")

        def area(path):
            with open(path, "rb") as f:
                part = f.read()
            size = struct.unpack_from("<H", part, cc.SL_OFF + 8)[0]
            return size, cc.read_scan_lists(part)[1], part

        ten = ";".join("B%d" % n for n in range(1, 11))
        text = head + "1,Site,390.000000,-,10.000000,DIG,1,T,%s,,\n" % ten
        cc.cmd_import(write(self.dir, "a.csv", text), self.path("p.bin"),
                      None)
        self.assertEqual(area(self.path("p.bin"))[0], 1216)

        full = ";".join("B%d" % n for n in range(1, 33))
        text = head + (
            "1,Site,390.000000,-,10.000000,DIG,1,T,%s,,\n"
            "2,Groupe,390.000000,,0,DIG,1,T,,B32,1234567\n"
            "3,FM,145.000000,,0,FM,1,FM,,B32,5\n" % full)
        cc.cmd_import(write(self.dir, "b.csv", text), self.path("p.bin"),
                      None)
        size, sl, part = area(self.path("p.bin"))
        self.assertEqual(size, 2888)
        self.assertEqual(cc.channel_banks(sl, 0), full)
        rec = cc.read_chan_area(part)[0][1]
        self.assertEqual((rec[14], rec[15]), (32, 0xB5))
        self.assertEqual(struct.unpack_from("<I", rec, 64)[0], 1234567)
        cc.cmd_export(self.path("p.bin"), self.path("out.csv"))
        out = read_rows(self.path("out.csv"))
        self.assertEqual([(r["Roaming"], r["Gssi"]) for r in out],
                         [("", ""), ("B32", "1234567"), ("", "")])
        with self.assertRaises(ValueError):
            cc.bank_slot(sl, "B33")

    def test_location_past_512(self):
        bad = OLD_CSV.replace("2,M17,", "513,M17,")
        with self.assertRaises(ValueError):
            cc.cmd_import(write(self.dir, "bad.csv", bad),
                          self.path("p.bin"), None)

    def test_area_wins_over_the_image(self):
        """Once the firmware has the channel area, the image is old."""
        img = legacy_row(cc.blank_image(),
                         {"Location": "1", "Name": "Image",
                          "Frequency": "145.500000"})
        part = v8_partition(img)
        work = cc.work_image(cc.best_image(part))
        work[cc.used_off(0)] = 0
        cc.apply_row(work, {"Location": "200", "Name": "Area",
                            "Frequency": "430.000000"})
        cc.write_chan_area(part, work)
        with open(self.path("dump.bin"), "wb") as f:
            f.write(part)
        cc.cmd_export(self.path("dump.bin"), self.path("out.csv"))
        rows = read_rows(self.path("out.csv"))
        self.assertEqual([(r["Location"], r["Name"]) for r in rows],
                         [("200", "Area")])

    def test_short_scan_lists_area_reads(self):
        """A scan lists area of an older firmware (688 bytes)."""
        part = bytearray(b"\xff" * cc.PART_SIZE)
        area = bytearray(cc.SL_AREA_V1)
        area[cc.BANKS_FLAGS] = 1
        hdr = cc.SL_MAGIC + struct.pack("<IHHI", 3, len(area),
                                        cc.crc_ccitt(area), 0)
        part[cc.SL_OFF:cc.SL_OFF + cc.HDR_SIZE] = hdr
        part[cc.SL_OFF + cc.HDR_SIZE:
             cc.SL_OFF + cc.HDR_SIZE + len(area)] = area
        seq, got = cc.read_scan_lists(part)
        self.assertEqual(seq, 3)
        self.assertEqual(len(got), cc.SL_AREA)
        self.assertFalse(cc.is_skip(got, 400))


class ToneTest(unittest.TestCase):
    """CTCSS and DCS of an FM channel (core/fm_tone.c)."""

    SIDES = (None, ("Tone", 88.5), ("Tone", 254.1), ("DTCS", "023", "N"),
             ("DTCS", "023", "R"), ("DTCS", "754", "N"))

    def test_firmware_table(self):
        path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                            "..", "openrtx", "src", "core", "fm_tone.c")
        with open(path) as f:
            text = f.read().split("DCS_CODE_NUM] =")[1].split("};")[0]
        self.assertEqual([c[1:] for c in
                          text.replace("{", "").replace(",", " ").split()],
                         cc.DCS_CODES)

    def test_csv_round_trip(self):
        for tx in self.SIDES:
            for rx in self.SIDES:
                row = {"Location": "7", "Frequency": "145.5", "Mode": "FM"}
                row.update(cc.tone_columns(tx, rx))
                img = cc.work_image(cc.blank_image())
                index = 6
                cc.apply_row(img, row)
                base = cc.ch_off(index)
                self.assertEqual(cc.tone_get(img, base, True), tx)
                self.assertEqual(cc.tone_get(img, base, False), rx)
                out = cc.channel_row(img, index)
                self.assertEqual({k: out[k] for k in cc.tone_columns(tx, rx)},
                                 cc.tone_columns(tx, rx))

    def test_bytes(self):
        img = cc.work_image(cc.blank_image())
        base = cc.ch_off(0)
        cc.tone_set(img, base, True, ("DTCS", "025", "R"))
        # Older firmware: no CTCSS there, so no tone
        self.assertEqual(bytes(img[base + 89:base + 94]).hex(), "00000081b6")
        cc.tone_set(img, base, True, None)
        self.assertEqual(bytes(img[base + 89:base + 94]).hex(), "00000081b4")

    def test_old_bytes_are_no_dcs(self):
        img = cc.work_image(cc.blank_image())
        base = cc.ch_off(0)
        img[base + 89:base + 94] = bytes.fromhex("2424000f00")
        self.assertIsNone(cc.tone_get(img, base, True))
        self.assertIsNone(cc.tone_get(img, base, False))

    def test_unknown_code(self):
        with self.assertRaises(ValueError):
            cc.row_tones({"Tone": "DTCS", "DtcsCode": "024"})


if __name__ == "__main__":
    unittest.main()
