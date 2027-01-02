#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""
The CHIRP driver against a stand-in for chirp that behaves as CHIRP's
settings do (values checked, changed() tracked, list index by int()):
every mode, the digital fields and every setting, read, written back
unchanged (same bytes) and changed (read back as set). Runs on the
single-file module CHIRP loads. With ~/c62/backup_avant_ui_*.bin (the
radio's dump) present, its codeplug is round-tripped too, read only.

python3 scripts/test_chirp_driver.py
"""

import glob
import importlib.util
import os
import re
import struct
import subprocess
import sys
import tempfile
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import c62_chirp as c62  # noqa: E402
import c62_fields as cf  # noqa: E402

MODES = ("WFM", "FM", "NFM", "AM", "NAM", "DV", "USB", "LSB", "CW", "RTTY",
         "DIG", "PKT", "NCW", "NCWR", "CWR", "P25", "Auto", "RTTYR",
         "FSK", "FSKR", "DMR", "DN", "NXDN")


class InvalidValueError(Exception):
    pass


def fake_chirp():
    """chirp.chirp_common, chirp.settings and the rest the driver uses."""
    chirp = types.ModuleType("chirp")
    cc = types.ModuleType("chirp.chirp_common")
    cc.MODES = MODES
    cc.CHARSET_ASCII = "".join(chr(c) for c in range(32, 127))

    class Base:
        def __init__(self, *a, **k):
            pass

    class Memory:
        def __init__(self):
            self.number = 0
            self.empty = False
            self.name = ""
            self.freq = 0
            self.offset = 0
            self.duplex = ""
            self.mode = "FM"
            self.power = None
            self.skip = ""
            self.tmode = ""
            self.rtone = 88.5
            self.ctone = 88.5
            self.cross_mode = "Tone->Tone"
            self.dtcs = 23
            self.rx_dtcs = 23
            self.dtcs_polarity = "NN"
            self.extra = None

    class PowerLevel:
        def __init__(self, label, watts=0):
            self.label = label
            self.watts = watts

        def __float__(self):
            return float(self.watts)

    class MemoryMapping:
        def __init__(self, model, index, name):
            self._model = model
            self._index = index
            self._name = name

        def get_name(self):
            return self._name

        def get_index(self):
            return self._index

    class MappingModel:
        def __init__(self, radio, name):
            self._radio = radio
            self._name = name

    cc.NamedBank = type("NamedBank", (MemoryMapping,), {})
    cc.MTOBankModel = type("MTOBankModel", (MappingModel,), {})
    cc.Memory = Memory
    cc.PowerLevel = PowerLevel
    cc.dBm_to_watts = lambda v: v
    for name in ("CloneModeRadio", "ExperimentalRadio", "RadioFeatures",
                 "RadioPrompts", "Status"):
        setattr(cc, name, type(name, (Base,), {}))

    st = types.ModuleType("chirp.settings")

    class Value:
        def __init__(self):
            self._current = None
            self._changed = False
            self._mutable = True

        def set_mutable(self, mutable):
            self._mutable = mutable

        def get_mutable(self):
            return self._mutable

        def set_value(self, value):
            if self._current is not None and value != self._current:
                self._changed = True
            self._current = value

        def get_value(self):
            return self._current

        def changed(self):
            return self._changed

        def __int__(self):
            return int(self._current)

        def __str__(self):
            return str(self._current)

        def __eq__(self, other):
            return self._current == other

    class Integer(Value):
        def __init__(self, lo, hi, current, step=1):
            Value.__init__(self)
            self.lo, self.hi = lo, hi
            self.set_value(current)

        def set_value(self, value):
            value = int(value)
            if not self.lo <= value <= self.hi:
                raise InvalidValueError("%d not in %d..%d" %
                                        (value, self.lo, self.hi))
            Value.set_value(self, value)

    class Boolean(Value):
        def __init__(self, current, mem_vals=(0, 1)):
            Value.__init__(self)
            self.set_value(current)

        def set_value(self, value):
            Value.set_value(self, bool(value))

        def __bool__(self):
            return bool(self._current)

    class List(Value):
        def __init__(self, options, current=None, current_index=0):
            Value.__init__(self)
            self.options = list(options)
            self.set_value(self.options[int(current_index)]
                           if current is None else current)

        def set_value(self, value):
            if isinstance(value, int):
                value = self.options[value]
            if value not in self.options:
                raise InvalidValueError(value)
            Value.set_value(self, value)

        def __int__(self):
            return self.options.index(self._current)

    class String(Value):
        def __init__(self, lo, hi, current, autopad=True,
                     charset=cc.CHARSET_ASCII, mem_pad_char=" "):
            Value.__init__(self)
            self.lo, self.hi, self.autopad = lo, hi, autopad
            self.charset = charset
            self.set_value(current)

        def set_value(self, value):
            if not self.lo <= len(value) <= self.hi:
                raise InvalidValueError("%r: %d..%d chars" %
                                        (value, self.lo, self.hi))
            for ch in value:
                if ch not in self.charset:
                    raise InvalidValueError("%r: bad char" % value)
            if self.autopad:
                value = value.ljust(self.hi)
            Value.set_value(self, value)

    class Group:
        def __init__(self, name, shortname, *elements):
            if "%" in name:
                raise ValueError(name)
            self._name = name
            self._elements = {}
            self._order = []
            for e in elements:
                self.append(e)

        def get_name(self):
            return self._name

        def append(self, element):
            key = element.get_name()
            if key in self._elements:
                raise ValueError("duplicate setting %s" % key)
            self._elements[key] = element
            self._order.append(key)

        def __iter__(self):
            return iter([self._elements[k] for k in self._order])

        def __getitem__(self, key):
            return self._elements[key]

        def __len__(self):
            return len(self._order)

    class Setting(Group):
        def __init__(self, name, shortname, value):
            Group.__init__(self, name, shortname)
            self._value = value

        def get_name(self):
            return self._name

        @property
        def value(self):
            return self._value

        def changed(self):
            return self._value.changed()

    class Settings(list):
        def __init__(self, *groups):
            list.__init__(self, groups)

    st.RadioSettingValueInteger = Integer
    st.RadioSettingValueBoolean = Boolean
    st.RadioSettingValueList = List
    st.RadioSettingValueString = String
    st.RadioSettingGroup = Group
    st.RadioSetting = Setting
    st.RadioSettings = Settings

    directory = types.ModuleType("chirp.directory")
    directory.registered = []
    directory.register = lambda cls: directory.registered.append(cls) or cls
    errors = types.ModuleType("chirp.errors")
    errors.RadioError = type("RadioError", (Exception,), {})
    memmap = types.ModuleType("chirp.memmap")

    class MemoryMapBytes:
        def __init__(self, data):
            self.data = bytes(data)

        def get_packed(self):
            return self.data

    memmap.MemoryMapBytes = MemoryMapBytes
    mods = {"chirp": chirp, "chirp.chirp_common": cc,
            "chirp.directory": directory, "chirp.errors": errors,
            "chirp.memmap": memmap, "chirp.settings": st}
    for k, v in mods.items():
        if "." in k:
            setattr(chirp, k.split(".")[1], v)
    return mods


def load_driver():
    """The single-file module, as CHIRP's Load Module runs it."""
    tmp = tempfile.mkdtemp()
    out = os.path.join(tmp, "chirp_c62_openrtx_single.py")
    subprocess.check_call([sys.executable,
                           os.path.join(HERE, "make_chirp_module.py"),
                           "-o", out], stdout=subprocess.DEVNULL)
    sys.modules.update(fake_chirp())
    spec = importlib.util.spec_from_file_location("c62single", out)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


DRV = load_driver()


def radio_from(part):
    r = DRV.RetevisC62OpenRTX.__new__(DRV.RetevisC62OpenRTX)
    r.pipe = None
    r.status_fn = None
    r._mmap = sys.modules["chirp.memmap"].MemoryMapBytes(part)
    r.process_mmap()
    return r


def synthetic_part():
    """A version 8 image: one channel of each mode, digital data set."""
    img = c62.blank_image()
    img += bytearray(cf.IMAGE_V8 - len(img))
    struct.pack_into("<H", img, 4, 8)
    modes = list(cf.OPEN_MODES)
    legacy = img
    img = c62.work_image(legacy)        # channels at their working offsets
    for i, om in enumerate(modes):
        c62.apply_row(img, {
            "Location": str(i + 1), "Name": "CH %s" % om,
            "Frequency": "%.6f" % (145.0 + i * 0.0125), "Duplex": "",
            "Offset": "0", "Tone": "", "rToneFreq": "", "cToneFreq": "",
            "Mode": "NFM" if om == "FM" else "FM", "Power": "5",
            "OpenMode": om, "Can": "3" if om == "M17" else "",
            "Module": "B" if om == "M17" else ""})
        p = c62.ch_off(i)
        img[p + 48:p + 60] = b"description\x00"  # not a CHIRP field
    dv = c62.dv_off
    i = modes.index("DMR")
    struct.pack_into("<I", img, dv(i) + 48, 2080)
    img[dv(i)] = 3                      # RX list 3
    img[dv(i) + 1] = 0x80 | 7 | 0x20    # CC7, TS1
    i = modes.index("NXDN")
    img[dv(i)] = 12
    img[dv(i) + 1] = 0x40
    struct.pack_into("<H", img, dv(i) + 4, 65000)
    i = modes.index("YSF")
    img[dv(i) + 6:dv(i) + 10] = bytes([10, 20, 1, 3])
    img[dv(i) + 10:dv(i) + 20] = b"ALL       "
    i = modes.index("DSTAR")
    img[dv(i) + 20:dv(i) + 44] = b"CQCQCQ  F1ZXX  BF1ZXX  G"
    i = modes.index("DPMR")
    struct.pack_into("<I", img, dv(i) + 48, 12345)
    i = modes.index("T")
    p = c62.ch_off(i)
    struct.pack_into("<I", img, p + 94, 2081234)
    img[p + 98] = 0
    img[p + 99] = 2
    struct.pack_into("<I", img, cf.TETRA_GROUPS, 1001)
    img[cf.TETRA_GROUPS + 4:cf.TETRA_GROUPS + 9] = b"Paris"
    img = c62.storage_image(img)        # as an older firmware left it
    part = bytearray(b"\xff" * c62.PART_SIZE)
    hdr = c62.seal(img, 5)
    part[c62.SLOTS_OFF:c62.SLOTS_OFF + c62.HDR_SIZE] = hdr
    part[c62.SLOTS_OFF + c62.HDR_SIZE:
         c62.SLOTS_OFF + c62.HDR_SIZE + len(img)] = img
    ids = bytearray(c62.ID_AREA)
    ids[0:7] = b"Default"
    ids[12:18] = b"F1ZXX "[:6]
    ids[26] = 1
    struct.pack_into("<I", ids, 28, 2081111)
    c62.write_identities(part, ids, 3)
    sl = bytearray(c62.SL_AREA)
    sl[0:2] = b"2m"
    sl[10] = 1
    struct.pack_into("<III", sl, 12, 144000000, 146000000, 12500)
    c62.bank_slot(sl, "Relais")
    sl[c62.BANKS_FLAGS] |= 1
    c62.write_scan_lists(part, sl, 4)
    return bytes(part)


def state(r):
    """The codeplug, without its CRC (sealing for upload sets it)."""
    # The storage image as it would be sealed (channels 1-64 copied back
    # to it), then every channel of the working image
    img = c62.storage_image(r._img) + r._img[c62.WORK_EXT:]
    img[6:8] = b"\0\0"
    return (bytes(img), bytes(r._ids or b""), bytes(r._sl or b""))


def extra(mem, key):
    for s in mem.extra:
        if s.get_name() == key:
            return s
    raise KeyError(key)


class DriverTest(unittest.TestCase):
    def roundtrip(self, part):
        r = radio_from(part)
        before = state(r)
        for n in range(1, c62.CH_MAX + 1):
            r.set_memory(r.get_memory(n))
        self.assertEqual(state(r), before, "channels changed on rewrite")
        r.set_settings(r.get_settings())
        self.assertEqual(state(r), before, "settings changed on rewrite")
        return r

    def test_synthetic_roundtrip(self):
        r = self.roundtrip(synthetic_part())
        modes = list(cf.OPEN_MODES)
        want = {"FM": "NFM", "AM": "AM", "USB": "USB", "LSB": "LSB",
                "DMR": "DMR", "M17": "DIG", "T": "DIG", "DSTAR": "DV",
                "NXDN": "NXDN", "DPMR": "DIG", "YSF": "DN", "P25": "P25",
                "AUTO": "Auto"}
        for i, om in enumerate(modes):
            mem = r.get_memory(i + 1)
            self.assertEqual(mem.mode, want[om], om)
            self.assertEqual(str(extra(mem, "openmode").value), om)
        mem = r.get_memory(modes.index("DMR") + 1)
        self.assertEqual(int(extra(mem, "dmr_tg").value), 2080)
        self.assertEqual(int(extra(mem, "dmr_cc").value), 7)
        self.assertEqual(str(extra(mem, "dmr_ts").value), "1")
        self.assertEqual(int(extra(mem, "dmr_list").value), 3)
        mem = r.get_memory(modes.index("T") + 1)
        self.assertEqual(int(extra(mem, "tetra_issi").value), 2081234)
        self.assertEqual(int(extra(mem, "tetra_list").value), 2)
        mem = r.get_memory(modes.index("DSTAR") + 1)
        self.assertEqual(str(extra(mem, "dstar_rpt2").value), "F1ZXX  G")

    def test_mode_changes(self):
        r = radio_from(synthetic_part())
        # FM -> NXDN through OpenMode, with its fields
        mem = r.get_memory(1)
        extra(mem, "openmode").value.set_value("NXDN")
        extra(mem, "nxdn_ran").value.set_value(5)
        extra(mem, "nxdn_dst").value.set_value(300)
        r.set_memory(mem)
        mem = r.get_memory(1)
        self.assertEqual(mem.mode, "NXDN")
        self.assertEqual(int(extra(mem, "nxdn_ran").value), 5)
        self.assertEqual(int(extra(mem, "nxdn_dst").value), 300)
        # NXDN -> DMR through the CHIRP mode column
        mem.mode = "DMR"
        extra(mem, "dmr_cc").value.set_value(3)
        extra(mem, "dmr_ts").value.set_value("1")
        extra(mem, "dmr_call").value.set_value("Private")
        extra(mem, "dmr_tg").value.set_value(1234567)
        r.set_memory(mem)
        mem = r.get_memory(1)
        self.assertEqual(str(extra(mem, "openmode").value), "DMR")
        self.assertEqual(int(extra(mem, "dmr_cc").value), 3)
        self.assertEqual(str(extra(mem, "dmr_ts").value), "1")
        self.assertEqual(str(extra(mem, "dmr_call").value), "Private")
        self.assertEqual(int(extra(mem, "dmr_tg").value), 1234567)
        # DMR -> DIG keeps nothing digital it has no mode for: M17
        mem.mode = "DIG"
        r.set_memory(mem)
        self.assertEqual(str(extra(r.get_memory(1), "openmode").value),
                         "M17")
        # TETRA list and C4FM fields
        t = cf.OPEN_MODES.index("T") + 1
        mem = r.get_memory(t)
        extra(mem, "tetra_list").value.set_value(0)
        extra(mem, "tetra_issi").value.set_value(42)
        r.set_memory(mem)
        mem = r.get_memory(t)
        self.assertEqual(int(extra(mem, "tetra_list").value), 0)
        self.assertEqual(int(extra(mem, "tetra_issi").value), 42)
        y = cf.OPEN_MODES.index("YSF") + 1
        mem = r.get_memory(y)
        extra(mem, "ysf_dest").value.set_value("F1ZXX")
        extra(mem, "ysf_dt").value.set_value("DN")
        r.set_memory(mem)
        mem = r.get_memory(y)
        self.assertEqual(str(extra(mem, "ysf_dest").value), "F1ZXX")
        self.assertEqual(str(extra(mem, "ysf_dt").value), "DN")
        # P25: NAC in hexadecimal (000 is the default: any NAC, sends
        # $293), talkgroup
        q = cf.OPEN_MODES.index("P25") + 1
        mem = r.get_memory(q)
        d = c62.dv_off(q - 1)
        r._img[d + 2:d + 4] = b"\x00\x00"
        mem = r.get_memory(q)
        self.assertEqual(str(extra(mem, "p25_nac").value), "000")
        r.set_memory(mem)
        self.assertEqual(bytes(r._img[d + 2:d + 4]), b"\x00\x00")
        extra(mem, "p25_nac").value.set_value("3F7")
        extra(mem, "p25_tg").value.set_value(10200)
        r.set_memory(mem)
        mem = r.get_memory(q)
        self.assertEqual(str(extra(mem, "p25_nac").value), "3F7")
        self.assertEqual(int(extra(mem, "p25_tg").value), 10200)
        self.assertEqual(bytes(r._img[d + 2:d + 4]), b"\xf7\x03")
        # An NXDN channel with its source ID becomes P25: default NAC, not
        # the old ID; a NAC typed in the same edit wins
        for typed, want in ((None, b"\x00\x00"), ("293", b"\x93\x02")):
            mem = r.get_memory(1)
            extra(mem, "openmode").value.set_value("NXDN")
            r.set_memory(mem)
            d1 = c62.dv_off(0)
            r._img[d1 + 2:d1 + 4] = (1234).to_bytes(2, "little")
            mem = r.get_memory(1)
            extra(mem, "openmode").value.set_value("P25")
            if typed:
                extra(mem, "p25_nac").value.set_value(typed)
            r.set_memory(mem)
            self.assertEqual(bytes(r._img[d1 + 2:d1 + 4]), want)
        # The description CHIRP does not show is still there
        p = c62.ch_off(y - 1)
        self.assertEqual(bytes(r._img[p + 48:p + 59]), b"description")
        # A new channel
        mem = sys.modules["chirp.chirp_common"].Memory()
        mem.number = 40
        mem.freq = 438500000
        mem.mode = "DV"
        mem.name = "New"
        r.set_memory(mem)
        self.assertEqual(str(extra(r.get_memory(40), "openmode").value),
                         "DSTAR")

    def test_fm_bandwidth_and_power(self):
        r = radio_from(synthetic_part())
        base = c62.ch_off(0)

        def flags():
            return r._img[base + 1] & 3

        self.assertEqual(flags(), c62.BW_NARROW)
        rest = r._img[base + 1] & 0xFC
        mem = r.get_memory(1)
        self.assertFalse(bool(extra(mem, "fm_625").value))
        extra(mem, "fm_625").value.set_value(True)
        r.set_memory(mem)
        self.assertEqual(flags(), c62.BW_625)
        self.assertEqual(r._img[base + 1] & 0xFC, rest)
        # Read back, and rewritten unchanged
        mem = r.get_memory(1)
        self.assertEqual(mem.mode, "NFM")
        self.assertTrue(bool(extra(mem, "fm_625").value))
        r.set_memory(mem)
        self.assertEqual(flags(), c62.BW_625)
        # The mode column wins on a channel that had it
        mem.mode = "FM"
        r.set_memory(mem)
        self.assertEqual(flags(), c62.BW_WIDE)
        # Ticked on an FM channel
        mem = r.get_memory(1)
        extra(mem, "fm_625").value.set_value(True)
        r.set_memory(mem)
        self.assertEqual(flags(), c62.BW_625)
        mem = r.get_memory(1)
        extra(mem, "fm_625").value.set_value(False)
        r.set_memory(mem)
        self.assertEqual(flags(), c62.BW_NARROW)

        # Every power level, and one between two levels left alone
        levels = r.get_features().valid_power_levels
        self.assertEqual([float(p) for p in levels],
                         [0.5, 1, 1.5, 2, 2.5, 3, 3.5, 5])
        for level in levels:
            mem = r.get_memory(1)
            mem.power = level
            r.set_memory(mem)
            self.assertEqual(struct.unpack_from("<I", r._img, base + 2)[0],
                             int(float(level) * 1000))
            self.assertEqual(r.get_memory(1).power, level)
        for mw in (0, 4000, 4500, 10000):
            struct.pack_into("<I", r._img, base + 2, mw)
            r.set_memory(r.get_memory(1))
            self.assertEqual(struct.unpack_from("<I", r._img, base + 2)[0],
                             mw)

    def test_mode_talkgroups(self):
        """A mode change brings the talkgroup of the new mode back."""
        r = radio_from(synthetic_part())
        n = cf.OPEN_MODES.index("DMR") + 1
        p = c62.ch_off(n - 1)
        dst = struct.pack("<BBHIII", cf.CHAN_DST_MAGIC, cf.OP["DMR"], 0,
                          1, 10200, 7)
        r._img[p + 48:p + 64] = dst
        mem = r.get_memory(n)
        extra(mem, "openmode").value.set_value("P25")
        r.set_memory(mem)
        mem = r.get_memory(n)
        self.assertEqual(int(extra(mem, "p25_tg").value), 10200)
        # Typed in the same edit as the mode: the typed one wins
        extra(mem, "openmode").value.set_value("DPMR")
        extra(mem, "dpmr_called").value.set_value(99)
        r.set_memory(mem)
        mem = r.get_memory(n)
        self.assertEqual(int(extra(mem, "dpmr_called").value), 99)
        extra(mem, "openmode").value.set_value("DMR")
        r.set_memory(mem)
        self.assertEqual(int(extra(r.get_memory(n), "dmr_tg").value), 2080)
        # Not set up by the radio yet: bytes left alone
        r._img[p + 48:p + 60] = b"description\x00"
        mem = r.get_memory(n)
        extra(mem, "openmode").value.set_value("P25")
        r.set_memory(mem)
        self.assertEqual(bytes(r._img[p + 48:p + 60]), b"description\x00")

    def test_transmit_settings(self):
        """Settings appended to version 8, at the firmware's offsets."""
        r = radio_from(synthetic_part())
        grp = {g.get_name(): g for g in r.get_settings()}
        grp["radio"]["tx_freq_corr"].value.set_value(-50)
        grp["radio"]["mic_gain_fm"].value.set_value(-3)
        grp["radio"]["mic_gain_dig"].value.set_value(12)
        grp["radio"]["spec_sql_on"].value.set_value(True)
        grp["radio"]["spec_sql"].value.set_value(-95)
        grp["digital"]["dmr_moni_ts"].value.set_value(True)
        r.set_settings(list(grp.values()))
        tail = cf.SETTINGS_TAIL - cf.SETTINGS_PREFIX
        self.assertEqual(struct.unpack_from("<b", r._img, tail + 105)[0], -50)
        self.assertEqual(struct.unpack_from("<bbb", r._img, tail + 109),
                         (-3, 12, -95))
        self.assertEqual(r._img[tail + 104] & 0x20, 0x20)
        # Moni TS: 3 on; 1 and 2, a slot in older saves, read off
        self.assertEqual(r._img[tail + 94], 3)
        r._img[tail + 94] = 1
        f = [x for x in cf.digital_fields() if x.key == "dmr_moni_ts"][0]
        self.assertFalse(f.get(r._img))

    def test_menu_settings(self):
        """Shortcuts, spectrum, DMR repeater, bank roaming, wide bands."""
        r = radio_from(synthetic_part())
        grp = {g.get_name(): g for g in r.get_settings()}
        for n, digit in enumerate(cf.KEY_DIGITS):
            grp["keys"]["key%d" % digit].value.set_value(
                cf.KEY_ACTIONS[n + 1])
        grp["radio"]["spec_bins"].value.set_value("159")
        grp["radio"]["spec_jump"].value.set_value(20)
        grp["radio"]["spec_view"].value.set_value("Both")
        grp["radio"]["mic_noise"].value.set_value("Off")
        grp["radio"]["tone_burst"].value.set_value("1450 Hz")
        grp["digital"]["dmr_rpt_timing"].value.set_value("0 ms")
        grp["digital"]["dmr_ts_gate"].value.set_value("28 ms")
        grp["digital"]["dmr_hold"].value.set_value("Off")
        grp["digital"]["dmr_other_ts"].value.set_value("Off")
        grp["banks"]["bk1_roam"].value.set_value("15 s")
        grp["banks"]["bk1_weak"].value.set_value("-100")
        r.set_settings(list(grp.values()))
        img = r._img
        tail = cf.SETTINGS_TAIL - cf.SETTINGS_PREFIX
        # As key_action_set() packs actions 1 to 8
        self.assertEqual(img[tail + 112:tail + 118].hex(), "813010857120")
        self.assertEqual(img[tail + 118], 63 | 0x40)
        self.assertEqual(bytes(img[tail + 90:tail + 92]), bytes([159, 20]))
        self.assertEqual(img[tail + 104] & 0x58, 0x50)
        self.assertEqual((img[cf.SETTINGS + 89] >> 4) & 7, 3)
        self.assertEqual(bytes(img[cf.DMR + 6:cf.DMR + 8]), bytes([1, 15]))
        self.assertEqual(r._sl[cf.BANKS_OFF + 11], 0x22)
        lo, hi = r.get_features().valid_bands[1]
        self.assertTrue(lo <= 868000000 < hi)

    def test_key_actions_are_the_firmwares(self):
        src = os.path.join(HERE, "..", "openrtx", "src", "core",
                           "key_actions.c")
        with open(src, encoding="utf-8") as f:
            names = re.search(r"names\[\] = \{(.*?)\};", f.read(), re.S)[1]
        self.assertEqual(re.findall(r'"([^"]*)"', names), cf.KEY_ACTIONS)
        core = os.path.join(HERE, "c62", "studio", "c62core.js")
        with open(core, encoding="utf-8") as f:
            names = re.search(r"KEY_ACTIONS = \[(.*?)\];", f.read(), re.S)[1]
        self.assertEqual(len(re.findall(r'"([^"]*)"', names)),
                         len(cf.KEY_ACTIONS))

    def test_own_values_follow_the_identities(self):
        r = radio_from(synthetic_part())
        r._ids[48 * 8 + 1] = 1          # set up by the radio
        r.set_settings(r.get_settings())
        grp = {g.get_name(): g for g in r.get_settings()}
        for name, key in (("radio", "callsign"), ("digital", "dmr_id")):
            self.assertNotIn(key, [s.get_name() for s in grp[name]])
        grp["identities"]["id1_dmr"].value.set_value(2087654)
        grp["identities"]["id1_call"].value.set_value("F4NEW")
        r.set_settings(list(grp.values()))
        self.assertEqual(struct.unpack_from("<I", r._img, cf.DMR)[0], 2087654)
        self.assertEqual(c62.cstr(bytes(r._img[14:24])), "F4NEW")
        # 0 there would cost the contacts at the radio's next start
        struct.pack_into("<I", r._img, cf.DMR, 0)
        struct.pack_into("<I", r._img, cf.DMR + 8, 208)
        r._seal_part()
        self.assertEqual(struct.unpack_from("<I", r._img, cf.DMR)[0], 2087654)

    def test_settings(self):
        r = radio_from(synthetic_part())
        top = r.get_settings()
        names = [g.get_name() for g in top]
        for g in ("radio", "digital", "dmr_contacts", "dmr_lists",
                  "tetra_groups", "tetra_lists", "identities", "banks",
                  "ranges"):
            self.assertIn(g, names)
        grp = {g.get_name(): g for g in top}
        grp["radio"]["callsign"].value.set_value("F1ZXX")
        grp["radio"]["dual_watch"].value.set_value("Disp")
        grp["radio"]["scan_resume"].value.set_value("Never")
        grp["digital"]["dmr_id"].value.set_value(2081234)
        grp["digital"]["p25_hide_enc"].value.set_value(True)
        grp["dmr_contacts"]["dmrc1_id"].value.set_value(208)
        grp["dmr_contacts"]["dmrc1_priv"].value.set_value(True)
        grp["dmr_contacts"]["dmrc1_name"].value.set_value("France")
        grp["dmr_contacts"]["dmrc3_id"].value.set_value(9)
        grp["dmr_contacts"]["dmrc3_name"].value.set_value("Local")
        grp["tetra_groups"]["tg1_gssi"].value.set_value(1001)
        grp["tetra_groups"]["tg1_name"].value.set_value("Paris Nord")
        grp["tetra_groups"]["tg16_gssi"].value.set_value(1016)
        grp["identities"]["id2_used"].value.set_value(True)
        grp["identities"]["id2_call"].value.set_value("F4ALT")
        grp["identities"]["id_default"].value.set_value("2")
        grp["banks"]["bk2_label"].value.set_value("Simplex")
        grp["banks"]["bk2_used"].value.set_value(True)
        grp["ranges"]["sr1_hi"].value.set_value(145800000)
        r.set_settings(top)
        # List members: a checkbox per named contact or group
        top = r.get_settings()
        grp = {g.get_name(): g for g in top}
        grp["dmr_lists"]["dmrl1_mask_1"].value.set_value(True)
        grp["dmr_lists"]["dmrl1_mask_3"].value.set_value(True)
        grp["tetra_lists"]["tl2_mask_1"].value.set_value(True)
        grp["tetra_lists"]["tl2_mask_16"].value.set_value(True)
        r.set_settings(top)
        grp = {g.get_name(): g for g in r.get_settings()}
        self.assertEqual(str(grp["radio"]["callsign"].value), "F1ZXX")
        self.assertEqual(str(grp["radio"]["dual_watch"].value), "Disp")
        self.assertEqual(str(grp["radio"]["scan_resume"].value), "Never")
        self.assertEqual(int(grp["digital"]["dmr_id"].value), 2081234)
        self.assertTrue(bool(grp["digital"]["p25_hide_enc"].value))
        self.assertEqual(int(grp["dmr_contacts"]["dmrc1_id"].value), 208)
        self.assertTrue(bool(grp["dmr_contacts"]["dmrc1_priv"].value))
        self.assertEqual(struct.unpack_from("<I", r._img, cf.DMR + 8)[0],
                         0x80000000 | 208)
        lists = cf.dmr_list_fields(0)[1]
        self.assertEqual(lists.get(r._img), "1;3")
        self.assertTrue(bool(grp["dmr_lists"]["dmrl1_mask_3"].value))
        self.assertEqual(str(grp["tetra_groups"]["tg1_name"].value),
                         "Paris Nord")
        self.assertEqual(cf.tetra_list_fields(1)[1].get(r._img), "1;16")
        self.assertEqual(str(grp["identities"]["id2_call"].value), "F4ALT")
        self.assertEqual(str(grp["identities"]["id_default"].value), "2")
        self.assertEqual(str(grp["banks"]["bk2_label"].value), "Simplex")
        self.assertEqual(int(grp["ranges"]["sr1_hi"].value), 145800000)
        # Out of range is refused by the value, as in CHIRP
        with self.assertRaises(Exception):
            grp["radio"]["sql"].value.set_value(16)

    def test_lists_banks_and_greyed(self):
        r = radio_from(synthetic_part())
        top = r.get_settings()
        grp = {g.get_name(): g for g in top}
        grp["dmr_contacts"]["dmrc2_id"].value.set_value(2080)
        grp["dmr_contacts"]["dmrc2_name"].value.set_value("TG2080")
        grp["dmr_contacts"]["dmrc5_id"].value.set_value(1234567)
        grp["dmr_contacts"]["dmrc5_priv"].value.set_value(True)
        grp["dmr_contacts"]["dmrc5_name"].value.set_value("Bob")
        r.set_settings(top)
        d = cf.OPEN_MODES.index("DMR") + 1
        mem = r.get_memory(d)
        # The TG of the channel (2080) shows as its contact
        self.assertEqual(str(extra(mem, "dmr_contact").value),
                         "2 TG2080 TG 2080")
        # Fields of the other modes are greyed, the DMR ones are not
        self.assertTrue(extra(mem, "dmr_tg").value.get_mutable())
        self.assertFalse(extra(mem, "nxdn_ran").value.get_mutable())
        self.assertFalse(extra(mem, "can").value.get_mutable())
        self.assertTrue(extra(mem, "identity").value.get_mutable())
        # Picking a private contact sets the TG and the call
        extra(mem, "dmr_contact").value.set_value("5 Bob ID 1234567")
        r.set_memory(mem)
        mem = r.get_memory(d)
        self.assertEqual(int(extra(mem, "dmr_tg").value), 1234567)
        self.assertEqual(str(extra(mem, "dmr_call").value), "Private")
        # A typed TG wins over the contact list
        extra(mem, "dmr_tg").value.set_value(4000)
        r.set_memory(mem)
        mem = r.get_memory(d)
        self.assertEqual(int(extra(mem, "dmr_tg").value), 4000)
        self.assertEqual(str(extra(mem, "dmr_contact").value),
                         "TG / ID below")
        # Banks: a channel in two banks, then out of one
        model = r.get_bank_model()
        banks = model.get_mappings()
        self.assertEqual(len(banks), c62.BANK_MAX)
        mem = r.get_memory(3)
        model.add_memory_to_mapping(mem, banks[0])
        model.add_memory_to_mapping(mem, banks[4])
        banks[4].set_name("Simplex2")
        first = banks[0].get_name()
        names = [b.get_name() for b in model.get_memory_mappings(mem)]
        self.assertEqual(names, [first, "Simplex2"])
        self.assertEqual([m.number for m in
                          model.get_mapping_memories(banks[4])], [3])
        model.remove_memory_from_mapping(mem, banks[0])
        self.assertEqual([b.get_name() for b in
                          model.get_memory_mappings(mem)], ["Simplex2"])
        # set_memory leaves the banks alone
        r.set_memory(r.get_memory(3))
        self.assertEqual(c62.channel_banks(r._sl, 2), "Simplex2")
        # A bank past the tenth, a roaming channel over it, one group
        model.add_memory_to_mapping(r.get_memory(3), banks[31])
        self.assertIn("Bank 32", c62.channel_banks(r._sl, 2))
        t = cf.OPEN_MODES.index("T") + 1
        mem = r.get_memory(t)
        self.assertEqual(str(extra(mem, "roam_bank").value), "Off")
        extra(mem, "roam_bank").value.set_value("32 Bank 32")
        extra(mem, "tetra_gssi").value.set_value(1234567)
        r.set_memory(mem)
        again = radio_from(bytes(r._seal_part()))
        mem = again.get_memory(t)
        self.assertEqual(str(extra(mem, "roam_bank").value), "32 Bank 32")
        self.assertEqual(int(extra(mem, "tetra_gssi").value), 1234567)
        self.assertEqual(c62.roam_label(again._img, t - 1, again._sl),
                         "Bank 32")
        # Identities and module are lists
        mem = r.get_memory(1)
        self.assertIn("0 default", extra(mem, "identity").value.options)
        m17 = cf.OPEN_MODES.index("M17") + 1
        mem = r.get_memory(m17)
        extra(mem, "module").value.set_value("C")
        r.set_memory(mem)
        self.assertEqual(str(extra(r.get_memory(m17), "module").value), "C")

    def test_upload_image_reads_back(self):
        r = radio_from(synthetic_part())
        mem = r.get_memory(2)
        mem.name = "Changed"
        r.set_memory(mem)
        before = state(r)
        sealed = r._seal_part()
        again = radio_from(bytes(sealed))
        self.assertEqual(state(again), before)
        self.assertEqual(again.get_memory(2).name, "Changed")
        # Past the 64 of the storage image: in the channel area
        self.assertIsNotNone(c62.read_chan_area(sealed))
        mem = again.get_memory(2)
        mem.number = c62.CH_MAX
        mem.name = "Last"
        again.set_memory(mem)
        third = radio_from(bytes(again._seal_part()))
        self.assertEqual(third.get_memory(c62.CH_MAX).name, "Last")
        self.assertEqual(third.get_memory(2).name, "Changed")
        # Channels 1-64 are still in the storage image for older firmware
        img = c62.best_image(bytearray(third._seal_part()))
        self.assertEqual(c62.cstr(bytes(
            img[c62.CHANNELS + c62.CH_SIZE + 16:
                c62.CHANNELS + c62.CH_SIZE + 32])), "Changed")
        # Area sequences go up on each upload
        seqs = c62.read_chan_area(third._seal_part())[1]
        self.assertTrue(all(q >= 2 for q in seqs))

    def test_dcs(self):
        """CHIRP's tone fields to the radio's bytes and back."""
        r = radio_from(bytes(synthetic_part()))
        n = 1 + next(i for i in range(c62.CH_COUNT)
                     if r._img[c62.used_off(i)] and
                     r._img[c62.ch_off(i)] == c62.OP_FM)
        base = c62.ch_off(n - 1)
        cases = (("DTCS", "", 31, 23, "NR", ("031", "N"), ("031", "R")),
                 ("Cross", "DTCS->DTCS", 31, 754, "RN", ("031", "R"),
                  ("754", "N")),
                 ("Cross", "->DTCS", 23, 47, "NN", None, ("047", "N")),
                 ("Cross", "DTCS->", 47, 23, "NN", ("047", "N"), None))
        for tmode, cross, code, rx, pol, want_tx, want_rx in cases:
            mem = r.get_memory(n)
            mem.tmode, mem.cross_mode = tmode, cross
            mem.dtcs, mem.rx_dtcs, mem.dtcs_polarity = code, rx, pol
            r.set_memory(mem)
            for tx, want in ((True, want_tx), (False, want_rx)):
                self.assertEqual(c62.tone_get(r._img, base, tx),
                                 want and ("DTCS",) + want)
            back = r.get_memory(n)
            self.assertEqual(back.tmode, tmode)
            before = state(r)
            r.set_memory(back)
            self.assertEqual(state(r), before)
        mem = r.get_memory(n)
        mem.tmode = "TSQL"
        r.set_memory(mem)
        self.assertEqual(c62.tone_get(r._img, base, True)[0], "Tone")
        self.assertEqual(c62.tone_get(r._img, base, False)[0], "Tone")

    def test_junk_bytes_kept(self):
        """Bytes no mode or setting uses as they are: still written back
        as they were (out-of-range values shown at the nearest end)."""
        import random
        for seed in range(50):
            rnd = random.Random(seed)
            part = bytearray(synthetic_part())
            off = c62.SLOTS_OFF + c62.HDR_SIZE
            img = c62.best_image(part)
            for i in range(len(cf.OPEN_MODES)):
                d = cf.CH_DV + i * cf.CH_DV_SIZE
                img[d:d + cf.CH_DV_SIZE] = bytes(
                    rnd.randrange(256) for _ in range(cf.CH_DV_SIZE))
                p = cf.CHANNELS + i * cf.CH_SIZE
                img[p + 1] = rnd.randrange(256)
                img[p + 89:p + 100] = bytes(rnd.randrange(256)
                                            for _ in range(11))
            for a, b in ((8, 98), (304, 768), (cf.DMR, cf.IMAGE_V8)):
                img[a:b] = bytes(rnd.randrange(256) for _ in range(b - a))
            part[c62.SLOTS_OFF:off] = c62.seal(img, 5)
            part[off:off + len(img)] = img
            r = radio_from(bytes(part))
            before = state(r)
            for n in range(1, c62.CH_COUNT + 1):
                r.set_memory(r.get_memory(n))
            r.set_settings(r.get_settings())
            self.assertEqual(state(r), before, "seed %d" % seed)

    def test_radio_dump(self):
        dumps = sorted(glob.glob(os.path.expanduser(
            "~/c62/backup_avant_ui_*.bin")))
        if not dumps:
            self.skipTest("no radio dump")
        with open(dumps[0], "rb") as f:
            part = c62.partition_bytes(f.read())
        self.roundtrip(bytes(part))


if __name__ == "__main__":
    unittest.main()
