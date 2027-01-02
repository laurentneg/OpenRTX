# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Fields of the C62 codeplug beyond the CHIRP channel columns: the radio
settings, the digital settings, DMR contacts and receive lists, TETRA
groups and lists, identities, banks, scan ranges, and the digital fields
of each channel. Used by the CHIRP driver (chirp_c62_openrtx.py), with
no CHIRP import here so it can be tested alone.

Each field reads its value from the bytes and writes it back only when
it changes: an unchanged field leaves its bytes as they were, so a read
then a write gives the same image.

Layout: c62_storage_t (platform/drivers/NVM/c62_storage.h), settings_t,
dvConfig_t, dmrConfig_t, identityTable_t and scanRangeTable_t, all
packed, little-endian. The channels are those of the working image of
c62_chirp.py (ch_off, dv_off): the 512 of the channel area.
"""

import struct

from c62_chirp import ch_off, dv_off

# c62_storage_t offsets in the storage image (version 8)
SETTINGS = 8                # settings_t bytes 0..89
SETTINGS_PREFIX = 90
SETTINGS_TAIL = 11428       # settings_t bytes 90.. (version 8)
TETRA_GROUPS = 304          # tetraGroup_t[16], 20 bytes
TETRA_LISTS = 624           # tetraGroupList_t[8], 18 bytes
CHANNELS = 832              # channel prefix, 100 bytes each
CH_SIZE = 100
DV = 7232                   # dvConfig_t
CH_DV = 7452                # dvChan_t[64], 52 bytes each
CH_DV_SIZE = 52
DMR = 10780                 # dmrConfig_t (version 7)
IMAGE_V8 = 11460

TETRA_GROUP_MAX = 16
TETRA_LIST_MAX = 8
DMR_CONTACT_MAX = 32
DMR_LIST_MAX = 8
IDENTITY_MAX = 8
SCAN_RANGE_MAX = 16
BANK_MAX = 32
BANKS_OFF = 388             # in the scan lists area
BANK_REC = 28

OP = {"FM": 1, "DMR": 2, "M17": 3, "T": 4, "AM": 5, "DSTAR": 6,
      "NXDN": 7, "DPMR": 8, "USB": 9, "LSB": 10, "YSF": 11, "AUTO": 12,
      "P25": 15}
OP_NAME = {v: k for k, v in OP.items()}
OPEN_MODES = ["FM", "AM", "USB", "LSB", "DMR", "M17", "T", "DSTAR",
              "NXDN", "DPMR", "YSF", "P25", "AUTO"]

TIMERS = ["Off", "5 s", "10 s", "15 s", "20 s", "25 s", "30 s", "1 min",
          "2 min", "3 min", "4 min", "5 min", "15 min", "30 min",
          "45 min", "1 h"]
ASCII = "".join(chr(c) for c in range(32, 127))

# What a long press of a digit does, in the order the radio numbers them
# (core/key_actions.h): only ever append, as the firmware does
KEY_ACTIONS = ["None", "Dual Watch", "Reverse", "Mono", "Squelch", "Step",
               "Power", "Mode", "Bandwidth", "CTCSS/DCS", "Tone Burst",
               "DW Hold", "Extended RX", "Ch Display", "Header",
               "Brightness", "Flashlight", "Close Call"]
KEY_DIGITS = (1, 2, 3, 4, 6, 7, 8, 9)     # 5 opens the spectrum
# Seconds of the DMR reply hold the radio's menu offers, then off
DMR_HOLDS = [2, 3, 5, 8, 10, 15, 20, 30]
DMR_HOLD_OFF = 63
DMR_GATE_MAX = 30


class Field:
    """
    A value in one of the areas ("img", "ids", "sl"): kind "int"
    (fmt struct code, optional bit shift and width, lo..hi), "list"
    (an int whose values index options), "bool" (written as on, any
    other value but on read as off when on is not 1), "str" (size bytes,
    pad NUL or space), "mask" (a bit mask shown as "1;3;5") or "hex"
    (an int shown in hexadecimal, 0 as default when given).
    """

    def __init__(self, key, label, area, off, kind, fmt="B", shift=0,
                 width=None, lo=0, hi=None, options=None, size=0,
                 pad=b"\x00", values=None, default=None, zero=None,
                 on=1, alias=None):
        self.key = key
        self.label = label
        self.area = area
        self.off = off
        self.kind = kind
        self.fmt = fmt
        self.shift = shift
        self.width = width
        self.lo = lo
        self.options = options
        self.values = values
        self.size = size
        self.pad = pad
        self.default = default
        self.zero = zero
        self.on = on
        self.alias = alias or {}    # raw value read as another
        nbits = 8 * struct.calcsize(fmt)
        if width is None:
            width = nbits
        self.width = width
        if hi is None:
            hi = (len(options) - 1) if options else (1 << width) - 1
        self.hi = hi

    def fits(self, buf):
        """The field is in buf (older images are shorter)."""
        if buf is None:
            return False
        n = self.size if self.kind == "str" else struct.calcsize(self.fmt)
        return self.off + n <= len(buf)

    # Raw integer
    def _raw(self, buf):
        word = struct.unpack_from("<" + self.fmt, buf, self.off)[0]
        if self.fmt.islower():
            return word
        return (word >> self.shift) & ((1 << self.width) - 1)

    def _put_raw(self, buf, value):
        if self.fmt.islower():
            struct.pack_into("<" + self.fmt, buf, self.off, value)
            return
        word = struct.unpack_from("<" + self.fmt, buf, self.off)[0]
        mask = ((1 << self.width) - 1) << self.shift
        word = (word & ~mask) | ((value << self.shift) & mask)
        struct.pack_into("<" + self.fmt, buf, self.off, word)

    def get(self, buf):
        if self.kind == "str":
            raw = bytes(buf[self.off:self.off + self.size])
            raw = raw.split(b"\x00", 1)[0]
            text = raw.decode("latin1", "replace")
            text = "".join(c if c in ASCII else " " for c in text)
            return text.rstrip(" ") if self.pad == b" " else text
        raw = self._raw(buf)
        if self.kind == "bool":
            return bool(raw) if self.on == 1 else raw == self.on
        if self.kind == "list":
            raw = self.alias.get(raw, raw)
            if self.values is not None:
                return self.values.index(raw) if raw in self.values else 0
            return min(raw, len(self.options) - 1)
        if self.kind == "mask":
            return ";".join(str(i + 1) for i in range(self.width)
                            if raw & (1 << i))
        if self.kind == "int":
            return self.alias.get(raw, raw)
        if self.kind == "hex":
            # zero: the text of 0, also shown for a value past hi
            if self.zero is not None and (raw == 0 or raw > self.hi):
                return self.zero
            if raw == 0 and self.default is not None:
                raw = self.default
            return "%0*X" % ((self.hi.bit_length() + 3) // 4, raw)
        return raw

    def set(self, buf, value):
        """Write value if it differs from what the bytes say."""
        if self.get(buf) == value:
            return False
        if self.kind == "str":
            raw = str(value).encode("latin1", "replace")[:self.size]
            if self.pad == b" ":
                raw = raw.ljust(self.size, b" ")
            buf[self.off:self.off + self.size] = \
                raw + b"\x00" * (self.size - len(raw))
            return True
        if self.kind == "bool":
            self._put_raw(buf, self.on if value else 0)
        elif self.kind == "list":
            idx = int(value)
            self._put_raw(buf, self.values[idx] if self.values else idx)
        elif self.kind == "mask":
            mask = 0
            for part in str(value).replace(",", ";").split(";"):
                part = part.strip()
                if not part:
                    continue
                n = int(part)
                if not 1 <= n <= self.width:
                    raise ValueError("%s: %d is not 1..%d" %
                                     (self.label, n, self.width))
                mask |= 1 << (n - 1)
            self._put_raw(buf, mask)
        elif self.kind == "hex":
            try:
                value = int(str(value).strip().lstrip("$") or "0", 16)
            except ValueError:
                raise ValueError("%s: %r is not hexadecimal" %
                                 (self.label, value))
            if not self.lo <= value <= self.hi:
                raise ValueError("%s: %X is not %X..%X" %
                                 (self.label, value, self.lo, self.hi))
            self._put_raw(buf, value)
        else:
            value = int(value)
            if not self.lo <= value <= self.hi:
                raise ValueError("%s: %d is not %d..%d" %
                                 (self.label, value, self.lo, self.hi))
            self._put_raw(buf, value)
        return True


def _s(off):
    """Image offset of a settings_t field."""
    if off < SETTINGS_PREFIX:
        return SETTINGS + off
    return SETTINGS_TAIL + off - SETTINGS_PREFIX


def radio_fields():
    F = Field
    return [
        F("callsign", "Callsign", "img", _s(6), "str", size=9),
        F("brightness", "Brightness (%)", "img", _s(0), "int", hi=100),
        F("sql", "Squelch level", "img", _s(2), "int", hi=15),
        F("vox", "VOX level", "img", _s(3), "int", hi=15),
        F("tz", "UTC offset (half hours)", "img", _s(4), "int", fmt="b",
          lo=-24, hi=28),
        F("display_timer", "Backlight timer", "img", _s(16), "list",
          width=4, options=TIMERS),
        F("kbd_timer", "Keypad light timer", "img", _s(89), "list",
          width=4, options=TIMERS),
        F("macro_latch", "Quick menu latch", "img", _s(17), "bool",
          shift=4, width=1),
        F("battery_icon", "Battery as icon", "img", _s(29), "bool"),
        F("ch_display", "Channel display", "img", _s(86), "list",
          options=["Frequency", "Label", "Label + frequency", "Number",
                   "Label + number", "Label + frequency + number"]),
        F("dual_watch", "Dual watch", "img", _s(87), "list",
          options=["Off", "Recv", "Disp"]),
        F("dw_hold", "Dual watch hold", "img", _s(88), "list",
          options=["0.5 s", "1 s", "2 s"]),
        F("header", "Header", "img", _s(92), "list",
          options=["Full", "Compact"]),
        F("header_set", "Header chosen (else compact)", "img", _s(93),
          "bool", shift=2, width=1),
        F("scan_carrier", "Scan stops on a carrier", "img", _s(93), "bool",
          shift=3, width=1),
        F("scan_resume", "Scan resume", "img", _s(93), "list", shift=4,
          width=2, options=["5 s", "2 s", "Never"]),
        F("scan_range", "VFO scan range", "img", _s(93), "list", shift=6,
          width=2, options=["VFO +-1 MHz", "VFO +-5 MHz", "Band"]),
        F("extended_rx", "Extended RX (18-620, 840-1300 MHz)", "img",
          _s(17), "bool", shift=6, width=1),
        F("tx_freq_corr", "TX frequency correction (x10 Hz)", "img",
          _s(105), "int", fmt="b", lo=-125, hi=125),
        F("mic_gain_fm", "Mic Gain FM (dB)", "img", _s(109), "int",
          fmt="b", lo=-6, hi=6),
        F("mic_gain_dig", "Mic Gain Dig (dB)", "img", _s(110), "int",
          fmt="b", lo=-12, hi=12),
        F("spec_sql_on", "Spectrum squelch bar", "img", _s(104), "bool",
          shift=5, width=1),
        F("spec_sql", "Spectrum squelch bar level (dBm, 0 = -100)", "img",
          _s(111), "int", fmt="b", lo=-130, hi=0),
        F("mic_noise", "Mic Noise Red (digital)", "img", _s(104), "list",
          shift=6, width=1, options=["On", "Off"]),
        F("tone_burst", "Tone Burst", "img", _s(89), "list", shift=4,
          width=3, options=["1750 Hz", "2100 Hz", "1000 Hz", "1450 Hz"],
          alias={4: 0, 5: 1, 6: 2, 7: 3}),
        # 0 in these two: never set, the radio takes its default
        F("spec_bins", "Spectrum Cols", "img", _s(90), "list",
          options=["19", "39", "79", "159"], values=[19, 39, 79, 159],
          alias={0: 79}),
        F("spec_jump", "Spectrum Jump (steps)", "img", _s(91), "int", lo=2,
          hi=50, alias={0: 15}),
        F("spec_view", "Spec. View", "img", _s(104), "list", shift=3,
          width=2, options=["Spectrum", "Waterfall", "Both"],
          alias={3: 0}),
        F("vp_level", "Voice", "img", _s(17), "list", width=3,
          options=["Off", "Beep", "1", "2", "3"]),
        F("vp_phonetic", "Phonetic", "img", _s(17), "bool", shift=3,
          width=1),
    ]


def key_fields():
    """Settings > Key Shortcuts: 6 bits a key (core/key_actions.c)."""
    out = []
    for n, digit in enumerate(KEY_DIGITS):
        byte, shift = divmod(6 * n, 8)
        out.append(Field(
            "key%d" % digit, "Long press %d" % digit, "img",
            _s(112 + byte), "list", fmt="B" if shift <= 2 else "H",
            shift=shift, width=6, options=KEY_ACTIONS,
            # An action this list does not know reads as none
            values=list(range(len(KEY_ACTIONS)))))
    return out


def digital_fields():
    F = Field
    return [
        F("m17_can", "M17 CAN", "img", _s(16), "int", shift=4, width=4),
        F("m17_can_rx", "M17 check CAN on RX", "img", _s(18), "bool"),
        F("m17_dest", "M17 destination", "img", _s(19), "str", size=9),
        F("m17_meta", "M17 meta text", "img", _s(31), "str", size=52),
        F("tetra_afc_off", "TETRA frequency correction off", "img",
          _s(17), "bool", shift=5, width=1),
        F("dstar_msg", "D-STAR message", "img", DV + 36, "str", size=20,
          pad=b" "),
        F("dmr_id", "DMR radio ID", "img", DMR, "int", fmt="I",
          hi=16777215),
        F("dmr_moni_cc", "DMR Moni CC (any colour code)", "img", DMR + 4,
          "bool"),
        F("dmr_moni_tg", "DMR Moni TG (any talkgroup)", "img", DMR + 5,
          "bool"),
        F("dmr_moni_ts", "DMR Moni TS (both timeslots)", "img", _s(94),
          "bool", on=3),
        F("dmr_rpt_timing", "DMR Rpt timing", "img", DMR + 6, "list",
          options=["%d ms" % (5 * n) for n in range(12)],
          values=list(range(1, 13)), alias={0: 11}),
        F("dmr_ts_gate", "DMR TS gate", "img", DMR + 7, "list",
          options=["Off"] + ["%d ms" % (2 * n) for n in
                             range(DMR_GATE_MAX)],
          values=list(range(DMR_GATE_MAX + 1))),
        F("dmr_hold", "DMR Reply hold", "img", _s(118), "list", width=6,
          options=["%d s" % n for n in DMR_HOLDS] + ["Off"],
          values=DMR_HOLDS + [DMR_HOLD_OFF],
          alias=dict([(0, 5)] + [(n, DMR_HOLD_OFF)
                                 for n in range(31, 63)])),
        F("dmr_other_ts", "DMR Other TS", "img", _s(118), "list", shift=6,
          width=1, options=["On", "Off"]),
        F("p25_nofollow", "P25 stay on the control channel", "img",
          _s(104), "bool", shift=0, width=1),
        F("p25_hide_enc", "P25 hide encrypted calls", "img", _s(104),
          "bool", shift=1, width=1),
        F("p25_listed", "P25 listed talkgroups only", "img", _s(104),
          "bool", shift=2, width=1),
    ]


def dmr_contact_fields(i):
    F = Field
    off = DMR + 8 + 16 * i
    n = i + 1
    return [
        F("dmrc%d_id" % n, "%d ID (0 = empty)" % n, "img", off, "int",
          fmt="I", width=24, hi=16777215),
        F("dmrc%d_priv" % n, "%d Private" % n, "img", off, "bool",
          fmt="I", shift=31, width=1),
        F("dmrc%d_name" % n, "%d Name" % n, "img", off + 4, "str",
          size=12),
    ]


def dmr_list_fields(i):
    F = Field
    off = DMR + 520 + 16 * i
    n = i + 1
    return [
        F("dmrl%d_name" % n, "List %d name" % n, "img", off, "str",
          size=12),
        F("dmrl%d_mask" % n, "List %d contacts (1;5;7)" % n, "img",
          off + 12, "mask", fmt="I"),
    ]


def tetra_group_fields(i):
    F = Field
    off = TETRA_GROUPS + 20 * i
    n = i + 1
    return [
        F("tg%d_gssi" % n, "%d GSSI (0 = empty)" % n, "img", off, "int",
          fmt="I"),
        F("tg%d_name" % n, "%d Label" % n, "img", off + 4, "str",
          size=15),
    ]


def tetra_list_fields(i):
    F = Field
    off = TETRA_LISTS + 18 * i
    n = i + 1
    return [
        F("tl%d_name" % n, "List %d name" % n, "img", off, "str", size=15),
        F("tl%d_mask" % n, "List %d groups (1;2;5)" % n, "img", off + 16,
          "mask", fmt="H"),
    ]


def identity_fields(i):
    F = Field
    off = 48 * i
    n = i + 1
    return [
        F("id%d_used" % n, "%d In use" % n, "ids", off + 26, "bool"),
        F("id%d_label" % n, "%d Label" % n, "ids", off, "str", size=12),
        F("id%d_call" % n, "%d Callsign" % n, "ids", off + 12, "str",
          size=10),
        F("id%d_sfx" % n, "%d D-STAR suffix" % n, "ids", off + 22, "str",
          size=4),
        F("id%d_dmr" % n, "%d DMR ID" % n, "ids", off + 28, "int",
          fmt="I", hi=16777215),
        F("id%d_nxdn" % n, "%d NXDN ID" % n, "ids", off + 32, "int",
          fmt="H"),
        F("id%d_dpmr" % n, "%d dPMR ID" % n, "ids", off + 36, "int",
          fmt="I", hi=16777215),
        F("id%d_issi" % n, "%d TETRA ISSI" % n, "ids", off + 40, "int",
          fmt="I", hi=16777215),
    ]


def identity_default_field():
    return Field("id_default", "Default identity", "ids", 48 * 8, "list",
                 options=[str(n) for n in range(1, IDENTITY_MAX + 1)])


def range_fields(i):
    F = Field
    off = 24 * i
    n = i + 1
    return [
        F("sr%d_used" % n, "%d In use" % n, "sl", off + 10, "bool"),
        F("sr%d_label" % n, "%d Label" % n, "sl", off, "str", size=10),
        F("sr%d_lo" % n, "%d From (Hz)" % n, "sl", off + 12, "int",
          fmt="I"),
        F("sr%d_hi" % n, "%d To (Hz)" % n, "sl", off + 16, "int", fmt="I"),
        F("sr%d_step" % n, "%d Step (Hz, 0 = VFO)" % n, "sl", off + 20,
          "int", fmt="I"),
    ]


def range_default_field():
    return Field("sr_default", "VFO scan range", "sl", 24 * 16, "list",
                 options=["None"] + [str(n) for n in
                                     range(1, SCAN_RANGE_MAX + 1)])


def bank_fields(i):
    F = Field
    # Banks 11 to 32 are after the rest of the area (scan_area_c62.h)
    off = BANKS_OFF + BANK_REC * i if i < 10 else 1216 + 76 * (i - 10)
    n = i + 1
    return [
        F("bk%d_used" % n, "%d In use" % n, "sl", off + 10, "bool"),
        F("bk%d_label" % n, "%d Name" % n, "sl", off, "str", size=10),
        # Byte 11 (core/scan_banks.h): roaming check, weak signal level
        F("bk%d_roam" % n, "%d Roaming" % n, "sl", off + 11, "list",
          width=4, options=["Off", "15 s", "30 s", "60 s", "2 min"],
          values=[0, 2, 1, 3, 4]),
        F("bk%d_weak" % n, "%d Weak signal (dBm)" % n, "sl", off + 11,
          "list", shift=4, width=4,
          options=["-120", "-115", "-110", "-105", "-100"],
          values=[4, 3, 0, 1, 2], alias={n: 0 for n in range(5, 16)}),
    ]


# The radio's own callsign and DMR ID, from before the identities
OWN_KEYS = ("callsign", "dmr_id")


def identities_valid(ids):
    """The radio has set its identities up (identityTable_t.flags)."""
    return ids is not None and bool(ids[48 * IDENTITY_MAX + 1] & 1)


def _default_identity(ids):
    """The record of the default identity, None when there is none."""
    if not identities_valid(ids):
        return None
    n = ids[48 * IDENTITY_MAX]
    rec = ids[48 * n:48 * n + 48] if n < IDENTITY_MAX else b""
    return bytes(rec) if rec and rec[26] == 1 else None


def own_follow_identity(img, ids):
    """
    The radio's own callsign and DMR ID follow the default identity, as
    when it is edited on the radio (_ui_identityMirrorDefault()).
    """
    rec = _default_identity(ids)
    if rec is None:
        return
    call = rec[12:22].split(b"\x00", 1)[0].rstrip(b" ")[:9]
    if call and call[:1] != b" ":
        img[_s(6):_s(6) + 10] = call.ljust(10, b"\x00")
    dmr_id = struct.unpack_from("<I", rec, 28)[0]
    if dmr_id and DMR + 4 <= len(img):
        struct.pack_into("<I", img, DMR, dmr_id)


def dmr_id_guard(img, ids):
    """
    A radio ID of 0 makes the radio start with the DMR settings of a new
    one, without the contacts and the RX lists (state_init()): never
    send it with some.
    """
    if len(img) < DMR + 648 or any(img[DMR:DMR + 4]) or \
            not any(img[DMR + 8:DMR + 648]):
        return
    own_follow_identity(img, ids)
    if not any(img[DMR:DMR + 4]):
        struct.pack_into("<I", img, DMR, 1)


def settings_groups(has_ids, has_sl, img=None, own=True):
    """
    [(group key, title, [Field])] for the Settings tab; with img, only
    the fields that image has (version 7 has no settings tail). own
    False leaves out the callsign and the DMR ID the identities replace.
    """
    groups = _groups(has_ids, has_sl)
    if not own:
        groups = [(key, title, [f for f in fields
                                if f.key not in OWN_KEYS])
                  for key, title, fields in groups]
    if img is None:
        return groups
    out = []
    for key, title, fields in groups:
        fields = [f for f in fields if f.area != "img" or f.fits(img)]
        if fields:
            out.append((key, title, fields))
    return out


def _groups(has_ids, has_sl):
    groups = [
        ("radio", "Radio", radio_fields()),
        ("keys", "Key Shortcuts", key_fields()),
        ("digital", "Digital", digital_fields()),
        ("dmr_contacts", "DMR contacts",
         [f for i in range(DMR_CONTACT_MAX) for f in dmr_contact_fields(i)]),
        ("dmr_lists", "DMR RX lists",
         [f for i in range(DMR_LIST_MAX) for f in dmr_list_fields(i)]),
        ("tetra_groups", "TETRA groups",
         [f for i in range(TETRA_GROUP_MAX) for f in tetra_group_fields(i)]),
        ("tetra_lists", "TETRA group lists",
         [f for i in range(TETRA_LIST_MAX) for f in tetra_list_fields(i)]),
    ]
    if has_ids:
        groups.append(("identities", "Identities",
                       [identity_default_field()] +
                       [f for i in range(IDENTITY_MAX)
                        for f in identity_fields(i)]))
    if has_sl:
        groups.append(("banks", "Banks",
                       [f for i in range(BANK_MAX) for f in bank_fields(i)]))
        groups.append(("ranges", "Scan ranges",
                       [range_default_field()] +
                       [f for i in range(SCAN_RANGE_MAX)
                        for f in range_fields(i)]))
    return groups


# ---------------------------------------------------------------- channels

def channel_fields(index):
    """
    Digital fields of channel index (0-based), as (field, modes): the
    modes whose value it is. The same bytes serve several modes (DMR
    keeps its talkgroup in the dPMR called ID, its RX list in the RAN),
    so a field is written only for a channel of one of its modes.
    """
    F = Field
    p = ch_off(index)
    d = dv_off(index)
    return [
        (F("dmr_tg", "DMR TG / ID", "img", d + 48, "int", fmt="I",
           hi=16777215), ("DMR",)),
        (F("dmr_list", "DMR RX list", "img", d, "list",
           options=["None"] + [str(n) for n in range(1, 9)]), ("DMR",)),
        (F("nxdn_ran", "NXDN RAN", "img", d, "int", hi=63), ("NXDN",)),
        (F("nxdn_bw", "NXDN bandwidth", "img", d + 1, "list", shift=6,
           width=1, options=["6.25 kHz", "12.5 kHz"]), ("NXDN",)),
        (F("nxdn_dst", "NXDN TG / destination", "img", d + 4, "int",
           fmt="H"), ("NXDN",)),
        (F("ysf_rx", "C4FM DG-ID RX (0 = all)", "img", d + 6, "int",
           hi=99), ("YSF",)),
        (F("ysf_tx", "C4FM DG-ID TX", "img", d + 7, "int", hi=99),
         ("YSF",)),
        (F("ysf_dest", "C4FM destination", "img", d + 10, "str", size=10,
           pad=b" "), ("YSF",)),
        (F("ysf_dev", "C4FM deviation", "img", d + 8, "list",
           options=["Wide", "Narrow"]), ("YSF",)),
        # Data FR (1) carries no voice: no longer offered, read as DN
        (F("ysf_dt", "C4FM data type", "img", d + 9, "list",
           options=["V/D-1", "DN", "VW"], values=[0, 2, 3],
           alias={1: 2}), ("YSF",)),
        (F("dstar_ur", "D-STAR UR", "img", d + 20, "str", size=8,
           pad=b" "), ("DSTAR",)),
        (F("dstar_rpt1", "D-STAR RPT1", "img", d + 28, "str", size=8,
           pad=b" "), ("DSTAR",)),
        (F("dstar_rpt2", "D-STAR RPT2", "img", d + 36, "str", size=8,
           pad=b" "), ("DSTAR",)),
        (F("dpmr_called", "dPMR called ID", "img", d + 48, "int",
           fmt="I", hi=16777215), ("DPMR",)),
        (F("tetra_issi", "TETRA ISSI", "img", p + 94, "int", fmt="I",
           hi=16777215), ("T",)),
        # P25 keeps its NAC in the NXDN source, its talkgroup in dPMR's
        (F("p25_nac", "P25 NAC (hex; 000 = default: any RX, TX 293; "
           "F7E any)", "img", d + 2, "hex", fmt="H", hi=0xFFF,
           zero="000"), ("P25",)),
        (F("p25_tg", "P25 talkgroup", "img", d + 48, "int", fmt="I",
           hi=65535), ("P25",)),
    ]


CHAN_DST_MAGIC = 0xD5
# Where channel_t.mode_dst keeps the destination of each of these modes
CHAN_DST_SLOT = {OP["DMR"]: 4, OP["P25"]: 8, OP["DPMR"]: 12}


def chan_dst_follow(img, index):
    """
    After the mode of a channel changed, as core/chan_dst.c: the
    talkgroup of the mode left is kept, the one of the new mode comes
    back. A channel the radio has not set up yet (no magic) is left to
    the radio.
    """
    p = ch_off(index)
    dst = p + 48                        # the description's first bytes
    called = dv_off(index) + 48
    if img[dst] != CHAN_DST_MAGIC or called + 4 > len(img):
        return
    mode, holder = img[p], img[dst + 1]
    if mode == holder:
        return
    if holder in CHAN_DST_SLOT:
        o = dst + CHAN_DST_SLOT[holder]
        img[o:o + 4] = img[called:called + 4]
    if mode in CHAN_DST_SLOT:
        o = dst + CHAN_DST_SLOT[mode]
        img[called:called + 4] = img[o:o + 4]
    img[dst + 1] = mode


def dmr_flags_get(img, index):
    """(colour code, timeslot, private) of a DMR channel."""
    f = img[dv_off(index) + 1]
    cc = (f & 15) if f & 0x80 else 1
    ts = 1 if (f & 0xA0) == 0xA0 else 2
    priv = (f & 0x90) == 0x90
    return cc, ts, priv


def dmr_flags_set(img, index, cc, ts, priv):
    if dmr_flags_get(img, index) == (cc, ts, bool(priv)):
        return False
    off = dv_off(index) + 1
    f = 0x80 | (cc & 15) | (0x20 if ts == 1 else 0) | \
        (0x10 if priv else 0) | (img[off] & 0x40)
    img[off] = f
    return True


def tetra_list_get(img, index):
    """0 = listen to all, else the group list 1..8."""
    p = ch_off(index)
    if img[p + 98] or img[p + 99] == 0 or img[p + 99] > TETRA_LIST_MAX:
        return 0
    return img[p + 99]


def tetra_list_set(img, index, value):
    if tetra_list_get(img, index) == value:
        return False
    p = ch_off(index)
    img[p + 98] = 0 if value else 1
    img[p + 99] = value
    return True
