# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
CHIRP driver for the Retevis C62 running OpenRTX.

Load in CHIRP: Help → Enable Developer Mode, restart, then
File → Load Module… and select this file (keep c62_chirp.py and
c62_codeplug.py next to it).

Preferred path: radio ON → Menu > Apps > PC link, then Download/Upload
over the programming cable (OCPL, 115200). Upload reboots the radio.

Fallback: burn mode + cskburn if PC link does not answer.
"""

from __future__ import annotations

import logging
import os
import shutil
import subprocess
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
CSK_CHIP = "6"  # Venus / CSK6, as in OpenRTX docs (-C 6)
CSK_BAUD = "115200"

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


def _port_name(pipe):
    """Serial device path CHIRP opened (cskburn needs the name, not the fd)."""
    for attr in ("port", "name", "_port"):
        value = getattr(pipe, attr, None)
        if isinstance(value, str) and value:
            return value
    raise errors.RadioError("No serial port path for cskburn")


def _find_cskburn():
    """Locate cskburn on Linux or Windows (cskburn.exe on PATH)."""
    for name in ("cskburn", "cskburn.exe"):
        path = shutil.which(name)
        if path:
            return path
    for candidate in (
            "/usr/local/bin/cskburn",
            "/usr/bin/cskburn",
            os.path.expandvars(r"%LOCALAPPDATA%\cskburn\cskburn.exe"),
            os.path.expandvars(r"%ProgramFiles%\cskburn\cskburn.exe"),
            r"C:\cskburn\cskburn.exe"):
        if candidate and os.path.isfile(candidate):
            return candidate
    raise errors.RadioError(
        "cskburn not found in PATH. Install the ListenAI release "
        "(cskburn.exe on Windows), then retry.")


def _cskburn(port, args, status_fn=None, msg="cskburn"):
    cmd = [
        _find_cskburn(),
        "-s", port,
        "-C", CSK_CHIP,
        "-b", CSK_BAUD,
        "-v",
    ] + list(args)
    LOG.info("Running: %s", " ".join(cmd))
    if status_fn:
        st = chirp_common.Status()
        st.msg = msg
        st.max = 1
        st.cur = 0
        status_fn(st)
    try:
        # Exclusive access: CHIRP must not hold the port open
        proc = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            timeout=120,
            check=False,
        )
    except FileNotFoundError as exc:
        raise errors.RadioError("cskburn not found") from exc
    except subprocess.TimeoutExpired as exc:
        raise errors.RadioError("cskburn timed out") from exc
    if proc.returncode != 0:
        err = (proc.stderr or proc.stdout or "").strip()
        raise errors.RadioError(
            "cskburn failed (%d). Radio in burn mode?\n%s" %
            (proc.returncode, err[-500:]))
    if status_fn:
        st = chirp_common.Status()
        st.msg = msg + " OK"
        st.max = 1
        st.cur = 1
        status_fn(st)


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


def _release_pipe(pipe):
    """Let cskburn own the UART; CHIRP keeps a handle otherwise."""
    try:
        if pipe is not None and getattr(pipe, "is_open", True):
            pipe.close()
    except Exception:
        LOG.debug("pipe close failed", exc_info=True)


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
    Talk OCPL on CHIRP's open serial pipe.
    Transfers only CODEPLUG_SPAN (64 KiB): channels/settings/scan.
    write_data None → download; else upload then commit/reboot.
    """
    import struct
    import time

    if pipe is None:
        raise errors.RadioError("No serial pipe")
    try:
        pipe.timeout = 1.0
        if hasattr(pipe, "reset_input_buffer"):
            pipe.reset_input_buffer()
    except Exception:
        LOG.debug("pipe setup", exc_info=True)

    span = ocpl.CODEPLUG_SPAN
    max_read = ocpl.READ_CHUNK
    max_write = ocpl.WRITE_CHUNK

    def _send(cmd, payload=b""):
        pipe.write(ocpl.frame(cmd, payload))
        if hasattr(pipe, "flush"):
            pipe.flush()

    def _recv(expect, timeout=8.0):
        deadline = time.monotonic() + timeout
        buf = bytearray()
        while time.monotonic() < deadline:
            n = 0
            try:
                n = pipe.in_waiting
            except Exception:
                n = 256
            chunk = pipe.read(n or 256) if hasattr(pipe, "read") else b""
            if chunk:
                buf.extend(chunk)
                deadline = time.monotonic() + timeout
            while True:
                i = buf.find(ocpl.SYNC)
                if i < 0:
                    if len(buf) > 2:
                        del buf[:-1]
                    break
                if i:
                    del buf[:i]
                if len(buf) < 5:
                    break
                plen = buf[3] | (buf[4] << 8)
                need = 2 + 3 + plen + 2
                if plen > 4200:
                    del buf[0]
                    continue
                if len(buf) < need:
                    break
                body = bytes(buf[2:5 + plen])
                got = buf[5 + plen] | (buf[6 + plen] << 8)
                del buf[:need]
                if ocpl.crc_ccitt(body) != got:
                    raise errors.RadioError("OCPL CRC error")
                cmd = body[0]
                pay = body[3:]
                if cmd == ord("e"):
                    raise errors.RadioError(
                        "Radio OCPL error %d" % (pay[0] if pay else 0))
                if cmd != expect:
                    raise errors.RadioError(
                        "Unexpected OCPL 0x%02x" % cmd)
                return pay
            time.sleep(0.005)
        raise errors.RadioError(
            "No OCPL reply. Open Menu > Apps > PC link on the radio.")

    _status(status_fn, _("PC link hello"), 0, 1)
    _send(ord("H"))
    hello = _recv(ord("h"), timeout=3.0)
    if len(hello) < 7 or hello[0] < 1:
        raise errors.RadioError("Bad OCPL hello (flash firmware with PC link)")
    size = struct.unpack_from("<I", hello, 1)[0]
    if size != PART_SIZE:
        raise errors.RadioError("Unexpected partition size")
    if len(hello) >= 9:
        span = struct.unpack_from("<H", hello, 7)[0] or span
    if hello[0] >= 2:
        max_read = 1024
        max_write = 4096

    if write_data is None:
        out = bytearray(b"\xff" * PART_SIZE)
        off = 0
        while off < span:
            n = min(max_read, span - off)
            _send(ord("R"), struct.pack("<IH", off, n))
            pay = _recv(ord("r"), timeout=8.0)
            if len(pay) < 4 + n:
                raise errors.RadioError("Short OCPL read at 0x%x" % off)
            out[off:off + n] = pay[4:4 + n]
            off += n
            _status(status_fn, _("Reading codeplug"), off, span)
        return bytes(out)

    data = write_data
    if len(data) < span:
        data = data + b"\xff" * (span - len(data))
    data = data[:span]
    off = 0
    while off < span:
        n = min(max_write, span - off)
        _send(ord("W"), struct.pack("<I", off) + data[off:off + n])
        pay = _recv(ord("w"), timeout=15.0)
        if len(pay) < 6:
            raise errors.RadioError("Short OCPL write ack at 0x%x" % off)
        off += n
        _status(status_fn, _("Writing codeplug"), off, span)
    _send(ord("C"))
    try:
        _recv(ord("c"), timeout=2.0)
    except errors.RadioError:
        pass
    return None


@directory.register
class RetevisC62OpenRTX(chirp_common.CloneModeRadio,
                        chirp_common.ExperimentalRadio):
    """Retevis C62 with OpenRTX (PC link, cskburn fallback)."""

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
            "Prefer Menu > Apps > PC link (radio ON). Upload reboots.\n"
            "Burn mode + cskburn is only a fallback. Keep a full backup.")
        tip = _(
            "1. Radio ON, Menu > Apps > PC link (Waiting for CHIRP).\n"
            "2. Click OK.\n"
            "Upload reboots the radio; open PC link again next time.\n"
            "If PC link is not available: burn mode + cskburn instead\n"
            "(power off, hold lower side key, power on, screen dark).")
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
        try:
            data = _live_clone(self.pipe, status_fn=self.status_fn)
        except Exception as live_exc:
            # Only fall back to cskburn if PC link never answered.
            msg = str(live_exc)
            if "No OCPL reply" not in msg and "Bad OCPL hello" not in msg:
                raise errors.RadioError(
                    "PC link failed: %s\n"
                    "(Keep Apps > PC link open; reflash if needed.)" % msg
                ) from live_exc
            LOG.warning("PC link not open (%s); trying cskburn", live_exc)
            port = _port_name(self.pipe)
            _release_pipe(self.pipe)
            tmp = tempfile.NamedTemporaryFile(prefix="c62-storage-",
                                              suffix=".bin", delete=False)
            tmp.close()
            try:
                _cskburn(
                    port,
                    ["--read",
                     "0x%x:0x%x:%s" %
                     (PART_ADDR, ocpl.CODEPLUG_SPAN, tmp.name)],
                    status_fn=self.status_fn,
                    msg=_("Reading C62 codeplug (cskburn)"),
                )
                with open(tmp.name, "rb") as inp:
                    raw = inp.read()
                data = raw + b"\xff" * (PART_SIZE - len(raw))
            except Exception as csk_exc:
                raise errors.RadioError(
                    "PC link not answering, and cskburn failed: %s\n"
                    "Open Menu > Apps > PC link (radio ON), or use burn "
                    "mode with cskburn on PATH." % csk_exc
                ) from csk_exc
            finally:
                try:
                    os.unlink(tmp.name)
                except OSError:
                    pass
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
        try:
            _live_clone(self.pipe, write_data=bytes(part),
                        status_fn=self.status_fn)
            LOG.info("Uploaded via PC link (OCPL); radio reboots")
            self._part = part
            self._mmap = memmap.MemoryMapBytes(bytes(self._part))
            return
        except Exception as live_exc:
            msg = str(live_exc)
            if "No OCPL reply" not in msg and "Bad OCPL hello" not in msg:
                raise errors.RadioError(
                    "PC link failed: %s\n"
                    "(Keep Apps > PC link open; reflash if needed.)" % msg
                ) from live_exc
            LOG.warning("PC link not open (%s); trying cskburn", live_exc)
        port = _port_name(self.pipe)
        _release_pipe(self.pipe)
        tmp = tempfile.NamedTemporaryFile(prefix="c62-storage-",
                                          suffix=".bin", delete=False)
        tmp.close()
        try:
            with open(tmp.name, "wb") as out:
                out.write(part[:ocpl.CODEPLUG_SPAN])
            _cskburn(
                port,
                ["0x%x" % PART_ADDR, tmp.name],
                status_fn=self.status_fn,
                msg=_("Writing C62 codeplug (cskburn)"),
            )
            self._part = part
            self._mmap = memmap.MemoryMapBytes(bytes(self._part))
        except Exception as csk_exc:
            raise errors.RadioError(
                "PC link not answering, and cskburn failed: %s\n"
                "Open Menu > Apps > PC link, or burn mode + cskburn."
                % csk_exc
            ) from csk_exc
        finally:
            try:
                os.unlink(tmp.name)
            except OSError:
                pass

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
