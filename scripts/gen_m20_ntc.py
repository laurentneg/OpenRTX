#!/usr/bin/env python3
# SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
# SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
#
# SPDX-License-Identifier: GPL-3.0-or-later
"""
Print the M20 thermistor tables of openrtx/src/protocols/sonde/decm20.c.

The same tables as the Sonde M20 overlay of the UV-K1/K5 v3 firmware
(App/apps/sondem20/gen_assets.py, Apache-2.0), after radiosonde_auto_rx
m20mod: the ADC every 5 C from -120 C, decreasing with the temperature.
Rows 0..2 are the ranges of the main NTC, row 3 the humidity sensor NTC.
"""
import math

SH = (1.07303516e-03, 2.41296733e-04, 2.26744154e-06, 6.52855181e-08)
RS = (12.1e3, 36.5e3, 475.0e3)
RP = (1e20, 330.0e3, 2000.0e3)
T_MIN, T_STEP, T_N = -120, 5, 37


def t_of_r(r):
    l = math.log(r)
    return 1.0 / (SH[0] + SH[1] * l + SH[2] * l * l + SH[3] * l ** 3) - 273.15


def r_of_t(t):
    lo, hi = 1.0, 1e12
    for _ in range(200):
        mid = math.sqrt(lo * hi)
        if t_of_r(mid) > t:
            lo = mid
        else:
            hi = mid
    return lo


rows = []
for sc in range(3):
    row = []
    for k in range(T_N):
        r = r_of_t(T_MIN + T_STEP * k)
        x = RS[sc] / r + RS[sc] / RP[sc]
        row.append(max(0, min(4095, int(round(4095.0 / (x + 1.0))))))
    rows.append(row)
row = []
for k in range(T_N):
    r = 2.2e3 * math.exp(3650.0 * (1.0 / (T_MIN + T_STEP * k + 273.15)
                                   - 1.0 / 298.15))
    row.append(max(0, min(4095, int(round(4095.0 * r / (r + 22.1e3))))))
rows.append(row)

print("static const uint16_t ntc_tab[4][NTC_N] = {")
for row in rows:
    print("    {")
    for i in range(0, T_N, 10):
        print("        " + ", ".join("%4d" % v for v in row[i:i + 10]) + ",")
    print("    },")
print("};")
