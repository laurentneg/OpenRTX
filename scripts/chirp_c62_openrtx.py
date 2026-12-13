# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
CHIRP driver for the Retevis C62 running OpenRTX.

Load in CHIRP: Help → Enable Developer Mode, restart, then
File → Load Module… and select chirp_c62_openrtx_single.py, which
scripts/make_chirp_module.py builds from this file and its helpers
(c62_chirp.py, c62_codeplug.py): CHIRP's Load Module runs one file.

Radio ON with the programming cable plugged in, then Download/Upload:
the driver wakes the radio's PC link by itself (OCPL, 115200). Upload
reboots the radio. Menu > Apps > PC link also works, for tests.
"""

from __future__ import annotations

import logging
import os
import sys
import tempfile

LOG = logging.getLogger(__name__)

# Helper modules live beside this file
_SCRIPTS = os.path.dirname(os.path.abspath(__file__))
if _SCRIPTS not in sys.path:
    sys.path.insert(0, _SCRIPTS)

import c62_chirp as c62  # noqa: E402
import c62_codeplug as ocpl  # noqa: E402

try:
    from chirp import chirp_common, directory, errors, memmap
    from chirp.settings import (
        RadioSetting,
        RadioSettingGroup,
        RadioSettingValueInteger,
        RadioSettingValueList,
        RadioSettingValueString,
    )
except ImportError as exc:  # pragma: no cover
    raise SystemExit(
        "This file is a CHIRP module. Open it from CHIRP with "
        "File → Load Module… (Developer Mode on)."
    ) from exc

try:
    from chirp.locale import _
except Exception:  # pragma: no cover
    def _(s):
        return s


PART_ADDR = 0x2B0000
PART_SIZE = c62.PART_SIZE
POWER_LEVELS = [
    chirp_common.PowerLevel("1.0W", watts=1.0),
    chirp_common.PowerLevel("2.5W", watts=2.5),
    chirp_common.PowerLevel("5.0W", watts=5.0),
]

OPEN_MODES = ["FM", "AM", "M17", "T"]
VALID_BANDS = [
    (118000000, 174000000),
    (400000000, 480000000),
]


def _closest_power(watts):
    """Map a wattage to the nearest declared PowerLevel."""
    if watts is None or watts <= 0:
        watts = 5.0
    watts = float(watts)
    return min(
        POWER_LEVELS,
        key=lambda p: abs(chirp_common.dBm_to_watts(float(p)) - watts))


def _power_watts(power):
    if power is None:
        return 5.0
    return float(chirp_common.dBm_to_watts(float(power)))


def _status(status_fn, msg, cur=0, maxv=1):
    if not status_fn:
        return
    st = chirp_common.Status()
    st.msg = msg
    st.cur = cur
    st.max = maxv
    status_fn(st)


def _live_clone(pipe, write_data=None, status_fn=None):
    """
    OCPL on CHIRP's open serial pipe: wake the radio's PC link (no key
    to press on the radio), then read or write CODEPLUG_SPAN (64 KiB:
    channels, settings, identities, scan lists).
    write_data None: download, then the radio goes back to its screen.
    Otherwise: upload, then commit (the radio reboots).
    """
    if pipe is None:
        raise errors.RadioError("No serial pipe")
    link = ocpl.Ocpl(ser=pipe, baud=115200)
    _status(status_fn, _("Waking the radio"), 0, 1)
    try:
        link.open_link()
    except (TimeoutError, OSError) as exc:
        raise errors.RadioError(
            _("The radio does not answer.\n"
              "Check that it is on and that the programming cable is "
              "plugged in, then retry.\n(%s)") % exc) from exc
    span = link.span

    def progress(cur, total):
        _status(status_fn,
                _("Writing codeplug") if write_data is not None
                else _("Reading codeplug"), cur, total)

    try:
        if write_data is None:
            out = bytearray(b"\xff" * PART_SIZE)
            out[:span] = link.read_range(0, span, progress)
            link.quit()
            return bytes(out)
        data = bytes(write_data[:span])
        if len(data) < span:
            data += b"\xff" * (span - len(data))
        link.write_range(0, data, progress, commit=True)
        return None
    except (TimeoutError, OSError) as exc:
        try:
            link.quit()
        except Exception:
            pass
        raise errors.RadioError(_("PC link failed: %s") % exc) from exc


@directory.register
class RetevisC62OpenRTX(chirp_common.CloneModeRadio,
                        chirp_common.ExperimentalRadio):
    """Retevis C62 with OpenRTX (PC link)."""

    VENDOR = "Retevis"
    MODEL = "C62 OpenRTX"
    BAUD_RATE = 115200
    NEEDS_COMPAT_SERIAL = False

    _memsize = PART_SIZE

    @classmethod
    def get_prompts(cls):
        rp = chirp_common.RadioPrompts()
        rp.experimental = _(
            "Experimental OpenRTX driver for the Retevis C62.\n"
            "Upload reboots the radio. Keep a full backup.")
        tip = _(
            "1. Radio ON, programming cable plugged in.\n"
            "2. Click OK: the radio shows PC link by itself.\n"
            "Upload reboots the radio.")
        rp.pre_download = tip
        rp.pre_upload = tip
        return rp

    def get_features(self):
        rf = chirp_common.RadioFeatures()
        rf.has_bank = False
        rf.has_bank_index = False
        rf.has_bank_names = False
        rf.has_comment = False
        rf.has_tuning_step = False
        rf.has_name = True
        rf.has_offset = True
        rf.has_dtcs = False
        rf.has_rx_dtcs = False
        rf.has_dtcs_polarity = False
        rf.has_ctone = True
        rf.has_cross = True
        rf.has_settings = False
        rf.has_mode = True
        rf.can_odd_split = True
        rf.memory_bounds = (1, c62.CH_COUNT)
        rf.valid_bands = VALID_BANDS
        rf.valid_modes = ["FM", "NFM", "AM"]
        rf.valid_tmodes = ["", "Tone", "TSQL", "Cross"]
        rf.valid_cross_modes = ["Tone->Tone", "Tone->", "->Tone"]
        rf.valid_duplexes = ["", "+", "-", "split", "off"]
        rf.valid_power_levels = POWER_LEVELS
        rf.valid_name_length = 16
        rf.valid_characters = chirp_common.CHARSET_ASCII
        rf.valid_skips = ["", "S"]
        rf.valid_tuning_steps = [5.0, 6.25, 10.0, 12.5, 20.0, 25.0]
        return rf

    @classmethod
    def get_experimental_warning(cls):
        return cls.get_prompts().experimental

    def process_mmap(self):
        raw = self._mmap.get_packed() if hasattr(self._mmap, "get_packed") \
            else bytes(self._mmap)
        if len(raw) >= c62.PART_OFF + c62.PART_SIZE:
            self._part = bytearray(
                raw[c62.PART_OFF:c62.PART_OFF + c62.PART_SIZE])
        elif len(raw) >= c62.PART_SIZE:
            self._part = bytearray(raw[:c62.PART_SIZE])
        else:
            raise errors.RadioError("Image too small for C62 storage")
        img = c62.best_image(self._part)
        if img is None:
            raise errors.RadioError("No valid OpenRTX codeplug in image")
        self._img = img
        found = c62.read_identities(self._part)
        self._ids = found[1] if found is not None else None
        self._id_seq = found[0] if found is not None else 0
        lists = c62.read_scan_lists(self._part)
        self._sl = lists[1] if lists is not None else None
        self._sl_seq = lists[0] if lists is not None else 0

    def _seal_part(self):
        """Build the partition bytes to write (slots + ids + scan)."""
        part = bytearray(self._part)
        seq = 1
        for off in (c62.SLOTS_OFF, c62.SLOTS_OFF + c62.SLOT_SPAN):
            slot = c62.parse_slot(part, off)
            if slot is not None:
                seq = max(seq, slot[0] + 1)
        if self._ids is not None:
            c62.write_identities(part, self._ids, self._id_seq + 1)
        if self._sl is not None:
            c62.write_scan_lists(part, self._sl, self._sl_seq + 1)
        tmp = tempfile.NamedTemporaryFile(prefix="c62-storage-",
                                          suffix=".bin", delete=False)
        tmp.close()
        try:
            c62.write_partition(self._img, seq, tmp.name, part)
            with open(tmp.name, "rb") as inp:
                return bytearray(inp.read())
        finally:
            try:
                os.unlink(tmp.name)
            except OSError:
                pass

    def sync_in(self):
        data = _live_clone(self.pipe, status_fn=self.status_fn)
        if data is None or len(data) < c62.PART_SIZE:
            raise errors.RadioError(
                "Short read from radio (%d bytes)" %
                (0 if data is None else len(data)))
        self._mmap = memmap.MemoryMapBytes(bytes(data[:c62.PART_SIZE]))
        self.process_mmap()

    def sync_out(self):
        if not hasattr(self, "_img") or self._img is None:
            raise errors.RadioError("No image loaded")
        part = self._seal_part()
        _live_clone(self.pipe, write_data=bytes(part),
                    status_fn=self.status_fn)
        LOG.info("Uploaded via PC link (OCPL); radio reboots")
        self._part = part
        self._mmap = memmap.MemoryMapBytes(bytes(self._part))

    def get_raw_memory(self, number):
        index = number - 1
        if self._img[c62.CH_USED + index] == 0:
            return "empty"
        base = c62.CHANNELS + index * c62.CH_SIZE
        return self._img[base:base + c62.CH_SIZE].hex()

    def get_memory(self, number):
        mem = chirp_common.Memory()
        mem.number = number
        index = number - 1
        row = c62.channel_row(self._img, index, self._ids, self._sl)
        if row is None:
            mem.empty = True
            return mem

        mem.empty = False
        mem.name = row["Name"]
        mem.freq = int(round(float(row["Frequency"]) * 1_000_000))
        mem.offset = int(round(float(row["Offset"]) * 1_000_000))
        mem.duplex = row["Duplex"]
        mem.mode = row["Mode"]
        mem.power = _closest_power(float(row["Power"] or 5))
        mem.skip = row["Skip"]

        tone = row["Tone"]
        try:
            rtone = float(row["rToneFreq"]) if row["rToneFreq"] else 88.5
        except ValueError:
            rtone = 88.5
        try:
            ctone = float(row["cToneFreq"]) if row["cToneFreq"] else 88.5
        except ValueError:
            ctone = 88.5
        mem.rtone = rtone
        mem.ctone = ctone
        if tone == "Tone":
            mem.tmode = "Tone"
        elif tone == "TSQL":
            mem.tmode = "TSQL"
        elif tone == "RX":
            mem.tmode = "Cross"
            mem.cross_mode = "->Tone"
        else:
            mem.tmode = ""

        open_mode = row["OpenMode"] or "FM"
        can = str(row["Can"]) if row["Can"] != "" else "0"
        module = row["Module"] or ""
        identity = int(row["Identity"] or 0)
        banks = row["Banks"] or ""

        extra = RadioSettingGroup("extra", "OpenRTX")
        om_idx = OPEN_MODES.index(open_mode) if open_mode in OPEN_MODES else 0
        rs = RadioSetting(
            "openmode", "OpenMode",
            RadioSettingValueList(OPEN_MODES, current_index=om_idx))
        extra.append(rs)
        rs = RadioSetting(
            "can", "M17 CAN",
            RadioSettingValueInteger(0, 15, int(can) if can.isdigit() else 0))
        extra.append(rs)
        rs = RadioSetting(
            "module", "M17 Module",
            RadioSettingValueString(0, 1, module[:1], autopad=False))
        extra.append(rs)
        rs = RadioSetting(
            "identity", "Identity (0=default)",
            RadioSettingValueInteger(0, c62.ID_MAX, identity))
        extra.append(rs)
        rs = RadioSetting(
            "banks", "Banks (; separated)",
            RadioSettingValueString(0, 80, banks, autopad=False))
        extra.append(rs)
        mem.extra = extra
        return mem

    def set_memory(self, mem):
        index = mem.number - 1
        if mem.empty:
            self._img[c62.CH_USED + index] = 0
            base = c62.CHANNELS + index * c62.CH_SIZE
            self._img[base:base + c62.CH_SIZE] = b"\x00" * c62.CH_SIZE
            if self._ids is not None:
                self._ids[c62.ID_TABLE + index] = 0
            if self._sl is not None and self._sl[c62.BANKS_FLAGS] & 1:
                c62.set_bit(self._sl, c62.SKIP_OFF, index, False)
                for b in range(c62.BANK_MAX):
                    c62.set_bit(self._sl, c62.bank_rec(self._sl, b) + 12,
                                index, False)
            return

        open_mode = "FM"
        can = "0"
        module = ""
        identity = 0
        banks = ""
        if mem.extra:
            for setting in mem.extra:
                if setting.get_name() == "openmode":
                    open_mode = str(setting.value)
                elif setting.get_name() == "can":
                    can = str(int(setting.value))
                elif setting.get_name() == "module":
                    module = str(setting.value)
                elif setting.get_name() == "identity":
                    identity = int(setting.value)
                elif setting.get_name() == "banks":
                    banks = str(setting.value)

        # Tone mode → CSV tone label
        if mem.tmode == "Tone":
            tone = "Tone"
        elif mem.tmode == "TSQL":
            tone = "TSQL"
        elif mem.tmode == "Cross" and getattr(mem, "cross_mode", "") == "->Tone":
            tone = "RX"
        else:
            tone = ""

        power = _power_watts(mem.power)
        duplex = mem.duplex or ""
        if duplex == "split":
            # TX absolute in offset field for CHIRP split
            tx = mem.offset
            rx = mem.freq
            duplex = "+" if tx >= rx else "-"
            offset = abs(tx - rx) / 1_000_000
        elif duplex == "off":
            duplex = ""
            offset = 0.0
        else:
            offset = (mem.offset or 0) / 1_000_000

        row = {
            "Location": str(mem.number),
            "Name": mem.name or "",
            "Frequency": "%.6f" % (mem.freq / 1_000_000),
            "Duplex": duplex if duplex in ("+", "-") else "",
            "Offset": "%.6f" % offset,
            "Tone": tone,
            "rToneFreq": "%.1f" % mem.rtone,
            "cToneFreq": "%.1f" % mem.ctone,
            "Mode": mem.mode if mem.mode in ("FM", "NFM", "AM") else "FM",
            "Power": "%.3f" % power,
            "OpenMode": open_mode,
            "Can": can,
            "Module": module,
            "Identity": str(identity),
            "Skip": mem.skip or "",
            "Banks": banks,
        }
        c62.apply_row(self._img, row)

        if self._ids is not None:
            self._ids[c62.ID_TABLE + index] = identity
        elif identity:
            self._ids = bytearray(c62.ID_AREA)
            self._ids[c62.ID_TABLE + index] = identity

        if banks or (mem.skip == "S") or self._sl is not None:
            if self._sl is None:
                self._sl = bytearray(c62.SL_AREA)
            self._sl[c62.BANKS_FLAGS] |= 1
            c62.set_bit(self._sl, c62.SKIP_OFF, index, mem.skip == "S")
            for b in range(c62.BANK_MAX):
                c62.set_bit(self._sl, c62.bank_rec(self._sl, b) + 12,
                            index, False)
            for label in [x.strip() for x in banks.split(";") if x.strip()]:
                slot = c62.bank_slot(self._sl, label)
                c62.set_bit(self._sl, c62.bank_rec(self._sl, slot) + 12,
                            index, True)
