#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Cross-check of C62 Studio (c62core.js) against the Python tools:

  python3 scripts/c62/studio/test_studio.py dump.bin

Runs test_core.js on the dump, then checks that the unchanged seal is
byte for byte the one the CHIRP driver makes, that the CSV export is
c62_chirp.py's, and that Python reads the page's edits back.
"""

import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", ".."))
import c62_chirp as c  # noqa: E402


def python_seal(part):
    part = bytearray(part)
    img = c.best_image(part)
    seq = 1
    for off in (c.SLOTS_OFF, c.SLOTS_OFF + c.SLOT_SPAN):
        slot = c.parse_slot(part, off)
        if slot:
            seq = max(seq, slot[0] + 1)
    found = c.read_identities(part)
    if found:
        c.write_identities(part, found[1], found[0] + 1)
    lists = c.read_scan_lists(part)
    if lists:
        c.write_scan_lists(part, lists[1], lists[0] + 1)
    hdr = c.seal(img, seq)
    part[c.SLOTS_OFF:c.SLOTS_END] = b"\xff" * (c.SLOTS_END - c.SLOTS_OFF)
    part[c.SLOTS_OFF:c.SLOTS_OFF + c.HDR_SIZE] = hdr
    part[c.SLOTS_OFF + c.HDR_SIZE:c.SLOTS_OFF + c.HDR_SIZE + len(img)] = img
    return bytes(part)


def main():
    dump = sys.argv[1]
    fails = 0
    with tempfile.TemporaryDirectory() as out:
        subprocess.run(["node", os.path.join(HERE, "test_core.js"), dump,
                        out], check=True)
        with open(dump, "rb") as inp:
            part = c.partition_bytes(inp.read())
        with open(os.path.join(out, "js_seal.bin"), "rb") as inp:
            js_seal = inp.read()
        if js_seal != python_seal(part):
            print("FAIL seal differs from Python")
            fails += 1
        else:
            print("ok   seal is byte for byte Python's")
        py_csv = os.path.join(out, "py.csv")
        c.cmd_export(dump, py_csv)
        with open(py_csv) as a, open(os.path.join(out, "js.csv")) as b:
            if a.read() != b.read():
                print("FAIL CSV export differs from c62_chirp.py")
                fails += 1
            else:
                print("ok   CSV export is c62_chirp.py's")
        edit = os.path.join(out, "js_edit.bin")
        edit_csv = os.path.join(out, "py_edit.csv")
        c.cmd_export(edit, edit_csv)
        with open(edit_csv) as a, open(os.path.join(out, "js_edit.csv")) as b:
            if a.read() != b.read():
                print("FAIL Python reads the page's edits differently")
                fails += 1
            else:
                print("ok   Python reads the page's edits (ids, banks)")
    print("all passed" if not fails else "%d FAILED" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
