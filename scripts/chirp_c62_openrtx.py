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
module; TETRA ISSI and group list; P25 NAC and talkgroup) and the
identity. Contacts, RX lists, group lists and identities are picked by
name; the fields of the modes the channel is not in are greyed. Banks
are CHIRP's Banks tab: a channel can be in several. The
Settings tab has the radio and digital settings, the key shortcuts, the 32
DMR contacts and 8 RX lists (members ticked by name), the TETRA groups
(GSSI and label) and lists, the identities, the banks and the scan ranges
(c62_fields.py). The contacts database (9,308 entries, outside the
codeplug) is edited in C62 Studio (scripts/c62/studio) or with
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
# The levels of the radio's channel editor: 4 and 4.5 W would come out
# as 5 W does
POWER_LEVELS = [
    chirp_common.PowerLevel("%.1fW" % w, watts=w)
    for w in (0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5, 5.0)
]

OPEN_MODES = cf.OPEN_MODES
# Members of these lists are checked by name
MASK_OF = {"dmr_lists": "dmr_contacts", "tetra_lists": "tetra_groups"}
MODULES = ["All"] + [chr(c) for c in range(ord("A"), ord("Z") + 1)]
# CHIRP modes the radio has; DIG stands for M17, TETRA and dPMR
CHIRP_MODES = [m for m in ("FM", "NFM", "AM", "USB", "LSB", "DMR", "DV",
                           "DN", "NXDN", "P25", "Auto", "DIG")
               if m in chirp_common.MODES]
DIG_MODES = ("M17", "T", "DPMR")
VALID_BANDS = [
    # What the radio receives with Extended RX; 118-174 and 400-480 MHz
    # without it. It transmits on 136-174 and 400-480 MHz only.
    (18000000, 620000000),
    (840000000, 1300000000),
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
        return RadioSettingValueString(0, (field.hi.bit_length() + 3) // 4,
                                       value,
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


def _names(img, ids, key):
    """
    [(number, label)] of the records of a table that are in use: the
    DMR contacts, DMR lists, TETRA groups and lists, identities.
    """
    out = []
    if key == "identities":
        if ids is None:
            return out
        for i in range(c62.ID_MAX):
            rec = ids[i * c62.ID_REC:(i + 1) * c62.ID_REC]
            if rec[26] == 1:
                label = c62.cstr(bytes(rec[0:12])).strip() or \
                    c62.cstr(bytes(rec[12:22])).strip()
                out.append((i + 1, label or "?"))
        return out
    makers = {"dmr_contacts": (cf.dmr_contact_fields, cf.DMR_CONTACT_MAX),
              "dmr_lists": (cf.dmr_list_fields, cf.DMR_LIST_MAX),
              "tetra_groups": (cf.tetra_group_fields, cf.TETRA_GROUP_MAX),
              "tetra_lists": (cf.tetra_list_fields, cf.TETRA_LIST_MAX)}
    make, count = makers[key]
    for i in range(count):
        fields = make(i)
        if not all(f.fits(img) for f in fields):
            return out
        vals = {f.key.split("_", 1)[1]: f.get(img) for f in fields}
        if key == "dmr_contacts":
            if vals["id"]:
                out.append((i + 1, "%s %s %d" % (
                    vals["name"] or "?", "ID" if vals["priv"] else "TG",
                    vals["id"])))
        elif key == "tetra_groups":
            if vals["gssi"]:
                out.append((i + 1, "%s %d" % (vals["name"] or "?",
                                              vals["gssi"])))
        elif vals["name"]:
            out.append((i + 1, vals["name"]))
    return out


def _numbered(count, names, zero):
    """Options "0 zero", "1 name"... "count name" for a list field."""
    named = dict(names)
    return [zero] + ["%d %s" % (n, named.get(n, "(empty)"))
                     for n in range(1, count + 1)]


class C62Bank(chirp_common.NamedBank):
    """One of the radio's 32 banks (scan lists area)."""

    def get_name(self):
        sl = self._model._radio._sl
        slot = self._index
        if sl is not None and c62.bank_used(sl, slot):
            return c62.bank_label(sl, slot)
        return "Bank %d" % (slot + 1)

    def set_name(self, name):
        sl = self._model._radio._bank_area()
        off = c62.bank_rec(sl, self._index)
        c62.put_cstr(sl, off, c62.BANK_LABEL, str(name).strip())
        sl[off + c62.BANK_LABEL] = 1


class C62BankModel(chirp_common.MTOBankModel):
    """The radio's banks; a channel can be in several."""

    def __init__(self, radio):
        super().__init__(radio, "Banks")

    def get_num_mappings(self):
        return c62.BANK_MAX

    def get_mappings(self):
        return [C62Bank(self, i, "Bank %d" % (i + 1))
                for i in range(c62.BANK_MAX)]

    def add_memory_to_mapping(self, memory, bank):
        sl = self._radio._bank_area()
        off = c62.bank_rec(sl, bank.get_index())
        if sl[off + c62.BANK_LABEL] != 1:
            # A bank first used: it takes the name CHIRP shows
            c62.put_cstr(sl, off, c62.BANK_LABEL,
                         "Bank %d" % (bank.get_index() + 1))
            sl[off + c62.BANK_LABEL] = 1
        c62.set_bank(sl, bank.get_index(), memory.number - 1, True)

    def remove_memory_from_mapping(self, memory, bank):
        sl = self._radio._sl
        if sl is None or not c62.bank_has(sl, bank.get_index(),
                                          memory.number - 1):
            raise Exception("Memory %d is not in bank %s" %
                            (memory.number, bank.get_name()))
        c62.set_bank(sl, bank.get_index(), memory.number - 1, False)

    def get_mapping_memories(self, bank):
        sl = self._radio._sl
        if sl is None or not sl[c62.BANKS_FLAGS] & 1:
            return []
        return [self._radio.get_memory(ch + 1)
                for ch in range(c62.CH_MAX)
                if c62.bank_has(sl, bank.get_index(), ch)]

    def get_memory_mappings(self, memory):
        sl = self._radio._sl
        if sl is None or not sl[c62.BANKS_FLAGS] & 1:
            return []
        return [b for b in self.get_mappings()
                if c62.bank_has(sl, b.get_index(), memory.number - 1)]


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
    to press on the radio), then read or write the codeplug: the first
    64 KiB (settings, identities, scan lists) and the memory channel area
    (160 KiB, 512 channels) when the radio's firmware has one.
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
    ranges = link.codeplug_ranges()
    total = sum(n for _off, n in ranges)
    done = [0]

    def progress(cur, _total):
        _status(status_fn,
                _("Writing codeplug") if write_data is not None
                else _("Reading codeplug"), done[0] + cur, total)

    try:
        if write_data is None:
            out = bytearray(b"\xff" * PART_SIZE)
            for off, n in ranges:
                out[off:off + n] = link.read_range(off, n, progress)
                done[0] += n
            link.quit()
            return bytes(out)
        for i, (off, n) in enumerate(ranges):
            data = bytes(write_data[off:off + n])
            if len(data) < n:
                data += b"\xff" * (n - len(data))
            link.write_range(off, data, progress,
                             commit=(i == len(ranges) - 1))
            done[0] += n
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
        rf.has_bank = True
        rf.has_bank_index = False
        rf.has_bank_names = True
        rf.has_comment = False
        rf.has_tuning_step = False
        rf.has_name = True
        rf.has_offset = True
        rf.has_dtcs = True
        rf.has_rx_dtcs = True
        rf.has_dtcs_polarity = True
        rf.valid_dtcs_codes = [int(c) for c in c62.DCS_CODES]
        rf.has_ctone = True
        rf.has_cross = True
        rf.has_settings = True
        rf.has_mode = True
        rf.can_odd_split = True
        rf.memory_bounds = (1, c62.CH_MAX)
        rf.valid_bands = VALID_BANDS
        rf.valid_modes = list(CHIRP_MODES)
        rf.valid_tmodes = ["", "Tone", "TSQL", "DTCS", "Cross"]
        rf.valid_cross_modes = ["Tone->Tone", "Tone->", "->Tone",
                                "DTCS->", "->DTCS", "Tone->DTCS",
                                "DTCS->Tone", "DTCS->DTCS"]
        rf.valid_duplexes = ["", "+", "-", "split", "off"]
        rf.valid_power_levels = POWER_LEVELS
        rf.valid_name_length = 16
        rf.valid_characters = chirp_common.CHARSET_ASCII
        rf.valid_skips = ["", "S"]
        rf.valid_tuning_steps = [5.0, 6.25, 8.33, 10.0, 12.5, 20.0, 25.0]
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
        found = c62.read_identities(self._part)
        self._ids = found[1] if found is not None else None
        self._id_seq = found[0] if found is not None else 0
        # Working image: the storage image, then the 512 channels (from
        # the channel area, else the 64 of the image)
        self._img = c62.work_image(img, self._part, self._ids)
        area = c62.read_chan_area(self._part)
        self._chan_seqs = area[1] if area is not None else None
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
        cf.dmr_id_guard(self._img, self._ids)
        if self._ids is not None:
            # Channels 1-64 keep their identity there for older firmware
            c62.mirror_identities(self._img, self._ids)
            c62.write_identities(part, self._ids, self._id_seq + 1)
        if self._sl is not None:
            c62.write_scan_lists(part, self._sl, self._sl_seq + 1)
        tmp = tempfile.NamedTemporaryFile(prefix="c62-storage-",
                                          suffix=".bin", delete=False)
        tmp.close()
        try:
            c62.write_partition(self._img, seq, tmp.name, part,
                                self._chan_seqs)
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
        base = c62.ch_off(index)
        dvb = c62.dv_off(index)
        new = bytes(self._img[base:base + c62.CH_SIZE])
        out = bytearray(old)
        out[0] = new[0]
        flags = old[1]
        def width(v):
            # 3 is not used: wide, as the radio takes it
            return c62.BW_WIDE if (v & 3) == 3 else v & 3

        if open_mode == "FM" and width(old[1]) != width(new[1]):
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
            for tx in (False, True):
                tone = c62.tone_get(new, 0, tx)
                if c62.tone_get(old, 0, tx) != tone:
                    c62.tone_set(out, 0, tx, tone)
        if open_mode == "M17" and (old[89] & 0x0F) != (new[89] & 0x0F):
            out[89] = new[89]
        self._img[base:base + c62.CH_SIZE] = out
        self._img[dvb:dvb + c62.CH_DV_SIZE] = old_dv

    def _contact_ids(self):
        """IDs of the 32 DMR contacts of the codeplug (0 = empty)."""
        out = []
        for i in range(cf.DMR_CONTACT_MAX):
            f = cf.dmr_contact_fields(i)[0]
            out.append(f.get(self._img) if f.fits(self._img) else 0)
        return out

    def _set_digital(self, index, open_mode, extras, old_open=None):
        """The digital fields of the channel's mode, those changed."""
        # Another mode: its own talkgroup comes back, and what CHIRP
        # showed (the one of the mode left) is not written over it
        before = {f.key: _shown(f, self._img)
                  for f, _m in cf.channel_fields(index)
                  if f.key in ("dmr_tg", "p25_tg", "dpmr_called") and
                  f.fits(self._img)}
        called = [f.get(self._img) for f, _m in cf.channel_fields(index)
                  if f.key == "dmr_tg" and f.fits(self._img)]
        cf.chan_dst_follow(self._img, index)
        swapped = called != [f.get(self._img)
                             for f, _m in cf.channel_fields(index)
                             if f.key == "dmr_tg" and f.fits(self._img)]
        tg_field = None
        for field, _modes in cf.channel_fields(index):
            if field.key == "dmr_tg" and field.fits(self._img):
                tg_field = field
        old_tg = _shown(tg_field, self._img) if tg_field else None
        nac_field = [f for f, _m in cf.channel_fields(index)
                     if f.key == "p25_nac" and f.fits(self._img)]
        old_nac = nac_field[0].get(self._img) if nac_field else None
        for field, modes in cf.channel_fields(index):
            if open_mode in modes and field.key in extras and \
                    field.fits(self._img):
                value = _rs_get(field, extras[field.key])
                if swapped and before.get(field.key) == value:
                    continue
                _put(field, self._img, value)
        if open_mode == "DMR" and "dmr_cc" in extras:
            cf.dmr_flags_set(self._img, index, int(extras["dmr_cc"].value),
                             int(extras["dmr_ts"].value) + 1,
                             int(extras["dmr_call"].value) == 1)
        # A contact picked by name sets the TG, unless the TG was typed
        if open_mode == "DMR" and tg_field and "dmr_contact" in extras and \
                _shown(tg_field, self._img) == old_tg:
            pick = str(extras["dmr_contact"].value).split(" ", 1)[0]
            if pick.isdigit():
                n = int(pick)
                ids = self._contact_ids()
                if ids[n - 1] and ids[n - 1] != old_tg:
                    tg_field.set(self._img, ids[n - 1])
                    priv = cf.dmr_contact_fields(n - 1)[1].get(self._img)
                    cc, ts, _p = cf.dmr_flags_get(self._img, index)
                    cf.dmr_flags_set(self._img, index, cc, ts, priv)
        # P25 keeps its NAC where NXDN keeps its source ID: a channel that
        # becomes P25 starts on the default (000: any NAC, sends $293),
        # not on a stale NXDN ID (the radio's identity never goes there)
        if open_mode == "P25" and old_open != "P25" and nac_field and \
                nac_field[0].get(self._img) == old_nac:
            nac_field[0].set(self._img, "000")
        if open_mode == "T" and "tetra_list" in extras:
            cf.tetra_list_set(self._img, index,
                              int(extras["tetra_list"].value))
        if open_mode == "T" and "tetra_gssi" in extras:
            c62.gssi_set(self._img, index, int(extras["tetra_gssi"].value))
        if open_mode == "T" and "roam_bank" in extras:
            c62.roam_set(self._img, index,
                         int(extras["roam_bank"].value) - 1)

    def get_bank_model(self):
        return C62BankModel(self)

    def _bank_name(self, slot):
        if self._sl is not None and c62.bank_used(self._sl, slot):
            return c62.bank_label(self._sl, slot)
        return "(empty)"

    def _bank_area(self):
        """The scan lists area, made when the radio has none yet."""
        if self._sl is None:
            self._sl = bytearray(c62.SL_AREA)
        self._sl[c62.BANKS_FLAGS] |= 1
        return self._sl

    def _settings_img(self):
        """The storage image alone: an older version has fewer settings."""
        size = c62.VERSION_SIZES.get(c62.image_version(self._img))
        return self._img[:size] if size else self._img

    def _groups(self):
        # With identities, the radio's own callsign and DMR ID are theirs
        return cf.settings_groups(
            self._ids is not None, self._sl is not None,
            self._settings_img(), own=not cf.identities_valid(self._ids))

    def _area(self, name):
        return {"img": self._img, "ids": self._ids, "sl": self._sl}[name]

    def get_settings(self):
        top = RadioSettings()
        for key, title, fields in self._groups():
            group = RadioSettingGroup(key, title)
            for field in fields:
                area = self._area(field.area)
                if field.kind == "mask" and key in MASK_OF:
                    self._mask_settings(group, field, area, MASK_OF[key])
                    continue
                group.append(RadioSetting(
                    field.key, field.label,
                    _rs_value(field, _shown(field, area))))
            top.append(group)
        return top

    def _mask_settings(self, group, field, area, of):
        """A list's members, one checkbox per named contact or group."""
        names = dict(_names(self._img, self._ids, of))
        have = {int(x) for x in str(field.get(area)).split(";") if x}
        title = field.label.split(" (")[0]
        for n in range(1, field.width + 1):
            if n in names or n in have:
                group.append(RadioSetting(
                    "%s_%d" % (field.key, n),
                    "%s: %d %s" % (title, n, names.get(n, "(empty)")),
                    RadioSettingValueBoolean(n in have)))

    def set_settings(self, settings):
        ids = bytes(self._ids or b"")
        self._set_settings(settings)
        if bytes(self._ids or b"") != ids:
            cf.own_follow_identity(self._img, self._ids)

    def _set_settings(self, settings):
        fields = {}
        for _key, _title, group in self._groups():
            for field in group:
                fields[field.key] = field
        masks = {}
        for element in settings:
            if not isinstance(element, RadioSetting):
                self._set_settings(element)
                continue
            name = element.get_name()
            base, _sep, bit = name.rpartition("_")
            if bit.isdigit() and fields.get(base) is not None and \
                    fields[base].kind == "mask":
                masks.setdefault(base, {})[int(bit)] = bool(element.value)
                continue
            field = fields.get(name)
            if field is None:
                continue
            area = self._area(field.area)
            if _put(field, area, _rs_get(field, element)) and \
                    field.key.startswith("bk"):
                area[c62.BANKS_FLAGS] |= 1
        for key, bits in masks.items():
            field = fields[key]
            area = self._area(field.area)
            have = {int(x) for x in str(field.get(area)).split(";") if x}
            for n, on in bits.items():
                (have.add if on else have.discard)(n)
            field.set(area, ";".join(str(n) for n in sorted(have)))

    def get_raw_memory(self, number):
        index = number - 1
        if self._img[c62.used_off(index)] == 0:
            return "empty"
        base = c62.ch_off(index)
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
        elif tone in ("DTCS", "Cross"):
            mem.tmode = tone
            if tone == "Cross":
                mem.cross_mode = row["CrossMode"]
            if row["DtcsCode"]:
                mem.dtcs = int(row["DtcsCode"])
            if row["RxDtcsCode"]:
                mem.rx_dtcs = int(row["RxDtcsCode"])
            mem.dtcs_polarity = row["DtcsPolarity"]
        else:
            mem.tmode = ""

        open_mode = row["OpenMode"] or "FM"
        can = str(row["Can"]) if row["Can"] != "" else "0"
        module = row["Module"] or ""
        identity = int(row["Identity"] or 0)

        if mem.mode not in CHIRP_MODES:
            mem.mode = "DIG" if "DIG" in CHIRP_MODES else "FM"
        extra = RadioSettingGroup("extra", "OpenRTX")
        om_idx = OPEN_MODES.index(open_mode) if open_mode in OPEN_MODES else 0
        rs = RadioSetting(
            "openmode", "OpenMode (M17, T = TETRA, DPMR: CHIRP mode DIG)",
            RadioSettingValueList(OPEN_MODES, current_index=om_idx))
        extra.append(rs)
        # Each mode's fields; those of the other modes are greyed
        def add(name, label, value, modes=None):
            if modes is not None and open_mode not in modes:
                value.set_mutable(False)
            extra.append(RadioSetting(name, label, value))

        add("identity", "Identity",
            RadioSettingValueList(
                _numbered(c62.ID_MAX, _names(self._img, self._ids,
                                             "identities"), "0 default"),
                current_index=identity))
        add("fm_625", "FM 6.25 kHz (narrower than NFM)",
            RadioSettingValueBoolean(row["Bandwidth"] == "6.25"), ("FM",))
        add("can", "M17 CAN",
            RadioSettingValueInteger(0, 15, int(can) if can.isdigit() else 0),
            ("M17",))
        add("module", "M17 module",
            RadioSettingValueList(MODULES, current_index=(
                MODULES.index(module[:1]) if module[:1] in MODULES else 0)),
            ("M17",))
        # The working image has every channel's digital data
        cc, ts, priv = cf.dmr_flags_get(self._img, index)
        add("dmr_call", "DMR call",
            RadioSettingValueList(["Group", "Private"],
                                  current_index=1 if priv else 0),
            ("DMR",))
        add("dmr_cc", "DMR colour code",
            RadioSettingValueInteger(0, 15, cc), ("DMR",))
        add("dmr_ts", "DMR timeslot",
            RadioSettingValueList(["1", "2"], current_index=ts - 1),
            ("DMR",))
        contacts = _names(self._img, self._ids, "dmr_contacts")
        for field, modes in cf.channel_fields(index):
            if not field.fits(self._img):
                continue
            value = _shown(field, self._img)
            if field.key == "dmr_tg":
                # The codeplug's contacts by name, or the ID typed below
                ids = self._contact_ids()
                pick = 0
                for n, _label in contacts:
                    if ids[n - 1] == value:
                        pick = [c[0] for c in contacts].index(n) + 1
                        break
                add("dmr_contact", "DMR contact (or the TG / ID below)",
                    RadioSettingValueList(
                        ["TG / ID below"] + ["%d %s" % c for c in contacts],
                        current_index=pick), modes)
            if field.key == "dmr_list":
                rs = RadioSettingValueList(
                    _numbered(cf.DMR_LIST_MAX,
                              _names(self._img, self._ids, "dmr_lists"),
                              "None"), current_index=value)
            else:
                rs = _rs_value(field, value)
            add(field.key, field.label, rs, modes)
        add("tetra_list", "TETRA group list",
            RadioSettingValueList(
                _numbered(cf.TETRA_LIST_MAX,
                          _names(self._img, self._ids, "tetra_lists"),
                          "0 listen to all"),
                current_index=cf.tetra_list_get(self._img, index)),
            ("T",))
        add("tetra_gssi", "TETRA single GSSI (0: the list)",
            RadioSettingValueInteger(0, 16777215,
                                     c62.gssi_get(self._img, index)), ("T",))
        add("roam_bank", "Roaming over the bank",
            RadioSettingValueList(
                ["Off"] + ["%d %s" % (b + 1, self._bank_name(b))
                           for b in range(c62.BANK_MAX)],
                current_index=c62.roam_get(self._img, index) + 1), ("T",))
        mem.extra = extra
        return mem

    def set_memory(self, mem):
        index = mem.number - 1
        if mem.empty:
            self._img[c62.used_off(index)] = 0
            base = c62.ch_off(index)
            self._img[base:base + c62.CH_SIZE] = b"\x00" * c62.CH_SIZE
            dvb = c62.dv_off(index)
            self._img[dvb:dvb + c62.CH_DV_SIZE] = b"\x00" * c62.CH_DV_SIZE
            self._img[c62.id_off(index)] = 0
            if self._sl is not None and self._sl[c62.BANKS_FLAGS] & 1:
                c62.set_skip(self._sl, index, False)
                for b in range(c62.BANK_MAX):
                    c62.set_bank(self._sl, b, index, False)
            return

        base = c62.ch_off(index)
        dvb = c62.dv_off(index)
        was_used = self._img[c62.used_off(index)] != 0
        old_open = c62.OPEN_NAME.get(self._img[base]) if was_used else None
        old_prefix = bytes(self._img[base:base + c62.CH_SIZE])
        old_dv = bytes(self._img[dvb:dvb + c62.CH_DV_SIZE])

        ex_open = None
        can = "0"
        module = ""
        identity = 0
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
                    module = module if module in MODULES[1:] else ""
                elif setting.get_name() == "identity":
                    identity = int(setting.value)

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
        elif mem.tmode in ("DTCS", "Cross"):
            tone = mem.tmode
        else:
            tone = ""

        power = _power_watts(mem.power)
        if was_used:
            # A power between two levels stays if CHIRP's was not changed
            mw = int.from_bytes(old_prefix[2:6], "little")
            if mem.power is not None and float(mem.power) == float(
                    _closest_power(mw / 1000 or 5)):
                power = mw / 1000

        # 6.25 kHz is shown as NFM: ticked on any FM channel it applies,
        # a channel that had it and is now FM is wide
        fm_mode = mem.mode if mem.mode in ("FM", "NFM") else "FM"
        had_625 = was_used and old_open == "FM" and \
            (old_prefix[1] & 3) == c62.BW_625
        fm_625 = "fm_625" in extras and bool(extras["fm_625"].value)
        if fm_625 and not had_625:
            fm_mode = "NFM"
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
            "DtcsCode": "%03d" % mem.dtcs,
            "DtcsPolarity": mem.dtcs_polarity,
            "RxDtcsCode": "%03d" % mem.rx_dtcs,
            "CrossMode": mem.cross_mode if tone == "Cross" else "",
            "Mode": fm_mode,
            "Bandwidth": "6.25" if fm_625 else "",
            "Power": "%.3f" % power,
            "OpenMode": open_mode,
            "Can": can,
            "Module": module,
            "Identity": str(identity),
            "Skip": mem.skip or "",
            "Banks": "",
        }
        c62.apply_row(self._img, row)
        if was_used:
            self._keep_channel(index, old_prefix, old_dv, open_mode)
        self._set_digital(index, open_mode, extras, old_open)

        self._img[c62.id_off(index)] = identity
        if self._ids is None and identity:
            self._ids = bytearray(c62.ID_AREA)

        # Banks are CHIRP's bank model's (get_bank_model): left as they are
        if (mem.skip == "S") or self._sl is not None:
            c62.set_skip(self._bank_area(), index, mem.skip == "S")
