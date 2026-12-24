/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/chan_step.h"
#include "core/utils.h"
#include "rtx/rtx.h"

uint8_t chanStep_bandwidth(uint8_t bw, int dir, bool has625)
{
    static const uint8_t order[] = { BW_6_25, BW_12_5, BW_25 };
    int first = has625 ? 0 : 1;
    int at = 2;
    int i;

    for (i = 0; i < 3; i++)
        if (order[i] == bw)
            at = i;
    at += (dir > 0) ? 1 : -1;
    if (at > 2)
        at = first;
    else if (at < first)
        at = 2;
    return order[at];
}

const char *chanStep_bandwidthKhz(uint8_t bw)
{
    if (bw == BW_12_5)
        return "12.5";
    if (bw == BW_6_25)
        return "6.25";
    return "25";
}

uint32_t chanStep_power(uint32_t mw, int dir, bool all)
{
    static const uint16_t some[] = { 500, 1000, 2500, 5000 };
    /* 4 and 4.5 W drive the C62 PA as 5 W does: left out */
    static const uint16_t every[] = { 500,  1000, 1500, 2000,
                                      2500, 3000, 3500, 5000 };
    const uint16_t *levels = all ? every : some;
    int n = all ? (int) ARRAY_SIZE(every) : (int) ARRAY_SIZE(some);
    int i;

    if (dir > 0) {
        for (i = 0; i < n; i++)
            if (levels[i] > mw)
                return levels[i];
        return levels[0];
    }
    for (i = n - 1; i >= 0; i--)
        if (levels[i] < mw)
            return levels[i];
    return levels[n - 1];
}
