#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""
The single-file CHIRP module loads alone, as CHIRP's Load Module runs it
(no helper beside it), against a stand-in for the chirp package, and
downloads from the fake radio of test_c62_codeplug.py:
python3 scripts/test_chirp_module.py
"""

import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import types
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def fake_chirp():
    """The parts of chirp the driver touches."""
    chirp = types.ModuleType("chirp")
    cc = types.ModuleType("chirp.chirp_common")
    for name in ("CloneModeRadio", "ExperimentalRadio", "Memory",
                 "RadioFeatures", "RadioPrompts", "Status", "NamedBank",
                 "MTOBankModel"):
        setattr(cc, name, type(name, (), {}))
    cc.PowerLevel = lambda label, watts=0: (label, watts)
    cc.dBm_to_watts = lambda dbm: dbm
    cc.CHARSET_ASCII = "".join(chr(c) for c in range(32, 127))
    cc.MODES = ("FM", "NFM", "AM", "DV", "USB", "LSB", "DIG", "P25",
                "Auto", "DMR", "DN", "NXDN")
    directory = types.ModuleType("chirp.directory")
    directory.registered = []
    directory.register = lambda cls: directory.registered.append(cls) or cls
    errors = types.ModuleType("chirp.errors")
    errors.RadioError = type("RadioError", (Exception,), {})
    memmap = types.ModuleType("chirp.memmap")
    memmap.MemoryMapBytes = bytes
    settings = types.ModuleType("chirp.settings")
    for name in ("RadioSetting", "RadioSettingGroup", "RadioSettings",
                 "RadioSettingValueBoolean", "RadioSettingValueInteger",
                 "RadioSettingValueList", "RadioSettingValueString"):
        setattr(settings, name, type(name, (), {}))
    mods = {"chirp": chirp, "chirp.chirp_common": cc,
            "chirp.directory": directory, "chirp.errors": errors,
            "chirp.memmap": memmap, "chirp.settings": settings}
    for k, v in mods.items():
        if "." in k:
            setattr(chirp, k.split(".")[1], v)
    return mods


class SingleFileTest(unittest.TestCase):
    def test_loads_alone_and_downloads(self):
        tmp = tempfile.mkdtemp()
        try:
            out = os.path.join(tmp, "chirp_c62_openrtx_single.py")
            subprocess.check_call([sys.executable,
                                   os.path.join(HERE, "make_chirp_module.py"),
                                   "-o", out], stdout=subprocess.DEVNULL)
            saved_path = list(sys.path)
            saved_mods = dict(sys.modules)
            # No helper reachable: only the generated file's folder.
            sys.path[:] = [p for p in sys.path
                           if os.path.abspath(p or ".") != HERE]
            for name in ("c62_chirp", "c62_codeplug", "c62_fields"):
                sys.modules.pop(name, None)
            sys.modules.update(fake_chirp())
            try:
                spec = importlib.util.spec_from_file_location("c62mod", out)
                mod = importlib.util.module_from_spec(spec)
                spec.loader.exec_module(mod)
                reg = sys.modules["chirp.directory"].registered
                self.assertEqual(len(reg), 1)
                self.assertEqual(reg[0].MODEL, "C62 OpenRTX")

                sys.path.insert(0, HERE)
                from test_c62_codeplug import FakeRadio
                radio = FakeRadio()
                data = mod._live_clone(radio)
                span = mod.ocpl.CODEPLUG_SPAN
                self.assertEqual(data[:span], bytes(radio.part[:span]))
                self.assertTrue(radio.quit)
            finally:
                sys.path[:] = saved_path
                sys.modules.clear()
                sys.modules.update(saved_mods)
        finally:
            shutil.rmtree(tmp)


if __name__ == "__main__":
    unittest.main()
