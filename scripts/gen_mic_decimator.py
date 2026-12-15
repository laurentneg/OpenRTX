#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Low-pass of the microphone's 48 to 8 kHz decimator (mic_decim.c):
equiripple, 96 taps, flat to 3300 Hz (+-0.07 dB), -61 dB from 4700 Hz,
Q14. Prints the C table.

Usage: python3 scripts/gen_mic_decimator.py
"""

import numpy as np
from scipy import signal

TAPS = 96
h = signal.remez(TAPS, [0, 3300, 4700, 24000], [1, 0], weight=[1, 10],
                 fs=48000)
q = np.round(h / h.sum() * 16384).astype(int)
print("static const int16_t taps[MIC_DECIM_TAPS] = {")
for i in range(0, TAPS, 8):
    print("    " + ", ".join("%d" % v for v in q[i:i + 8]) + ",")
print("};")
