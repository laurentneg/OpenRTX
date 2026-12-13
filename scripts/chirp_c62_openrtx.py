# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
CHIRP driver for the Retevis C62 running OpenRTX.

Load in CHIRP: Help → Enable Developer Mode, restart, then
File → Load Module… and select chirp_c62_openrtx_single.py, which
scripts/make_chirp_module.py builds from this file and its helpers
(c62_chirp.py, c62_codeplug.py, c62_fields.py): CHIRP's Load Module
runs one file.

Radio ON with the programming cable plugged in, then Download/Upload:
the driver wakes the radio's PC link by itself (OCPL, 115200). Upload
reboots the radio. Menu > Apps > PC link also works, for tests.

Every mode of the radio: CHIRP's own (FM/NFM, AM, USB, LSB, DMR, DV =
D-STAR, DN = C4FM, NXDN, P25, Auto), and DIG for M17, TETRA and dPMR,
which the OpenMode field of the channel's extra settings names. The
extra settings also hold each digital mode's fields (DMR TG, call,
CC, TS, RX list; NXDN RAN, bandwidth, TG; C4FM DG-IDs, destination,
deviation, data type; D-STAR UR/RPT1/RPT2; dPMR called ID; M17 CAN and
module; TETRA ISSI and group list; P25 NAC and talkgroup), the
identity and the banks. The
Settings tab has the radio and digital settings, the 32 DMR contacts
and 8 RX lists, the TETRA groups (GSSI and label) and lists, the
identities, the banks and the scan ranges (c62_fields.py). The contacts
database (13,032 entries, outside the codeplug) stays with
scripts/c62_contacts.py. What CHIRP does not change keeps its bytes.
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
import c62_fields as cf  # noqa: E402

try:
    from chirp import chirp_common, directory, errors, memmap
    from chirp.settings import (
        RadioSetting,
        RadioSettingGroup,
        RadioSettings,
        RadioSettingValueBoolean,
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

OPEN_MODES = cf.OPEN_MODES
# CHIRP modes the radio has; DIG stands for M17, TETRA and dPMR
CHIRP_MODES = [m for m in ("FM", "NFM", "AM", "USB", "LSB", "DMR", "DV",
                           "DN", "NXDN", "P25", "Auto", "DIG")
               if m in chirp_common.MODES]
DIG_MODES = ("M17", "T", "DPMR")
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


def _shown(field, buf):
    """
    The value of a field as CHIRP shows it: a number out of the field's
    range (bytes of another mode, or never set) at the nearest end.
    """
    value = field.get(buf)
    if field.kind == "int":
        value = min(max(int(value), field.lo), field.hi)
    return value


def _put(field, buf, value):
    """Write a field only if the value is not the one shown."""
    if value == _shown(field, buf):
        return False
    return field.set(buf, value)


def _rs_value(field, value):
    """CHIRP value object of a c62_fields.Field."""
    if field.kind == "bool":
        return RadioSettingValueBoolean(bool(value))
    if field.kind == "list":
        return RadioSettingValueList(field.options, current_index=int(value))
    if field.kind == "str":
        return RadioSettingValueString(0, field.size, value, autopad=False)
    if field.kind == "mask":
        return RadioSettingValueString(0, 80, value, autopad=False)
    if field.kind == "hex":
        return RadioSettingValueString(0, (field.width + 3) // 4, value,
                                       autopad=False)
    return RadioSettingValueInteger(field.lo, field.hi, int(value))


def _rs_get(field, setting):
    """Value of a CHIRP setting, as c62_fields.Field.set takes it."""
    v = setting.value
    if field.kind == "bool":
        return bool(v)
    if field.kind in ("list", "int"):
        return int(v)
    return str(v).rstrip(" ") if field.pad == b" " else str(v)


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
        rf.has_settings = True
        rf.has_mode = True
        rf.can_odd_split = True
        rf.memory_bounds = (1, c62.CH_COUNT)
        rf.valid_bands = VALID_BANDS
        rf.valid_modes = list(CHIRP_MODES)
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

    def _keep_channel(self, index, old, old_dv, open_mode):
        """
        Back to the bytes the channel had, but for what CHIRP sets and
        changed: CHIRP has no field for the others (description,
        location, TETRA and digital data).
        """
        base = c62.CHANNELS + index * c62.CH_SIZE
        dvb = c62.CH_DV + index * c62.CH_DV_SIZE
        new = bytes(self._img[base:base + c62.CH_SIZE])
        out = bytearray(old)
        out[0] = new[0]
        flags = old[1]
        if open_mode == "FM" and ((old[1] & 3) == 0) != ((new[1] & 3) == 0):
            flags = (flags & ~0x03) | (new[1] & 0x03)
        def module(v):
            # 1..26 is A..Z, anything else #All
            return (v >> 3) if 1 <= (v >> 3) <= 26 else 0

        if open_mode == "M17" and module(old[1]) != module(new[1]):
            flags = (flags & 0x07) | (new[1] & 0xF8)
        out[1] = flags
        for lo, hi in ((2, 6), (6, 10), (10, 14)):
            if old[lo:hi] != new[lo:hi]:
                out[lo:hi] = new[lo:hi]
        if c62.cstr(old[16:48])[:16] != c62.cstr(new[16:48]):
            out[16:48] = new[16:48]
        if open_mode == "FM":
            def tone(v):
                # The tone when enabled and in the table, else none
                ok = (v & 1) and (v >> 1) < len(c62.TONES)
                return (v >> 1) if ok else None

            for b in (89, 90):
                if tone(old[b]) != tone(new[b]):
                    out[b] = new[b]
        if open_mode == "M17" and (old[89] & 0x0F) != (new[89] & 0x0F):
            out[89] = new[89]
        self._img[base:base + c62.CH_SIZE] = out
        self._img[dvb:dvb + c62.CH_DV_SIZE] = old_dv

    def _set_digital(self, index, open_mode, extras):
        """The digital fields of the channel's mode, those changed."""
        for field, modes in cf.channel_fields(index):
            if open_mode in modes and field.key in extras and \
                    field.fits(self._img):
                _put(field, self._img, _rs_get(field, extras[field.key]))
        if open_mode == "DMR" and "dmr_cc" in extras and \
                len(self._img) >= c62.CH_DV + c62.CH_COUNT * c62.CH_DV_SIZE:
            cf.dmr_flags_set(self._img, index, int(extras["dmr_cc"].value),
                             int(extras["dmr_ts"].value) + 1,
                             int(extras["dmr_call"].value) == 1)
        if open_mode == "T" and "tetra_list" in extras:
            cf.tetra_list_set(self._img, index,
                              int(extras["tetra_list"].value))

    def _area(self, name):
        return {"img": self._img, "ids": self._ids, "sl": self._sl}[name]

    def get_settings(self):
        top = RadioSettings()
        for key, title, fields in cf.settings_groups(
                self._ids is not None, self._sl is not None, self._img):
            group = RadioSettingGroup(key, title)
            for field in fields:
                group.append(RadioSetting(
                    field.key, field.label,
                    _rs_value(field, _shown(field, self._area(field.area)))))
            top.append(group)
        return top

    def set_settings(self, settings):
        fields = {}
        for _key, _title, group in cf.settings_groups(
                self._ids is not None, self._sl is not None, self._img):
            for field in group:
                fields[field.key] = field
        for element in settings:
            if not isinstance(element, RadioSetting):
                self.set_settings(element)
                continue
            field = fields.get(element.get_name())
            if field is None:
                continue
            area = self._area(field.area)
            if _put(field, area, _rs_get(field, element)) and \
                    field.key.startswith("bk"):
                area[c62.BANKS_FLAGS] |= 1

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

        if mem.mode not in CHIRP_MODES:
            mem.mode = "DIG" if "DIG" in CHIRP_MODES else "FM"
        extra = RadioSettingGroup("extra", "OpenRTX")
        om_idx = OPEN_MODES.index(open_mode) if open_mode in OPEN_MODES else 0
        rs = RadioSetting(
            "openmode", "OpenMode (M17, T = TETRA, DPMR: CHIRP mode DIG)",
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
        # Digital fields: each mode's, whichever the channel is
        has_dv = len(self._img) >= c62.CH_DV + c62.CH_COUNT * c62.CH_DV_SIZE
        if has_dv:
            cc, ts, priv = cf.dmr_flags_get(self._img, index)
            extra.append(RadioSetting(
                "dmr_call", "DMR call",
                RadioSettingValueList(["Group", "Private"],
                                      current_index=1 if priv else 0)))
            extra.append(RadioSetting(
                "dmr_cc", "DMR colour code",
                RadioSettingValueInteger(0, 15, cc)))
            extra.append(RadioSetting(
                "dmr_ts", "DMR timeslot",
                RadioSettingValueList(["1", "2"], current_index=ts - 1)))
        for field, _modes in cf.channel_fields(index):
            if not field.fits(self._img):
                continue
            extra.append(RadioSetting(field.key, field.label,
                                      _rs_value(field,
                                                _shown(field, self._img))))
        extra.append(RadioSetting(
            "tetra_list", "TETRA group list (0 = listen to all)",
            RadioSettingValueInteger(
                0, cf.TETRA_LIST_MAX, cf.tetra_list_get(self._img, index))))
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

        base = c62.CHANNELS + index * c62.CH_SIZE
        dvb = c62.CH_DV + index * c62.CH_DV_SIZE
        was_used = self._img[c62.CH_USED + index] != 0
        old_open = c62.OPEN_NAME.get(self._img[base]) if was_used else None
        old_prefix = bytes(self._img[base:base + c62.CH_SIZE])
        old_dv = bytes(self._img[dvb:dvb + c62.CH_DV_SIZE])

        ex_open = None
        can = "0"
        module = ""
        identity = 0
        banks = ""
        extras = {}
        if mem.extra:
            for setting in mem.extra:
                extras[setting.get_name()] = setting
                if setting.get_name() == "openmode":
                    ex_open = str(setting.value)
                elif setting.get_name() == "can":
                    can = str(int(setting.value))
                elif setting.get_name() == "module":
                    module = str(setting.value)
                elif setting.get_name() == "identity":
                    identity = int(setting.value)
                elif setting.get_name() == "banks":
                    banks = str(setting.value)

        # The mode: OpenMode when it was changed, else CHIRP's (DIG
        # keeps M17, TETRA or dPMR, M17 for a new one)
        chirp_open = c62.FROM_CHIRP.get(mem.mode)
        if ex_open is not None and ex_open != old_open:
            open_mode = ex_open
        elif chirp_open is not None:
            open_mode = chirp_open
        elif old_open in DIG_MODES:
            open_mode = old_open
        elif ex_open in DIG_MODES:
            open_mode = ex_open
        else:
            open_mode = "M17"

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
            "Mode": mem.mode if mem.mode in ("FM", "NFM") else "FM",
            "Power": "%.3f" % power,
            "OpenMode": open_mode,
            "Can": can,
            "Module": module,
            "Identity": str(identity),
            "Skip": mem.skip or "",
            "Banks": banks,
        }
        c62.apply_row(self._img, row)
        if was_used:
            self._keep_channel(index, old_prefix, old_dv, open_mode)
        self._set_digital(index, open_mode, extras)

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
