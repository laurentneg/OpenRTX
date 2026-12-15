/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <string.h>
#include "core/mic_decim.h"

/* Q14, from scripts/gen_mic_decimator.py */
static const int16_t taps[MIC_DECIM_TAPS] = {
    -10,  -6,   -4,   1,    9,    19,   29,   35,   35,   27,   11,   -11,
    -33,  -50,  -56,  -47,  -23,  14,   53,   85,   100,  88,   50,   -9,
    -77,  -135, -165, -155, -99,  -4,   109,  212,  275,  272,  191,  37,
    -161, -359, -502, -536, -421, -138, 298,  844,  1429, 1971, 2388, 2614,
    2614, 2388, 1971, 1429, 844,  298,  -138, -421, -536, -502, -359, -161,
    37,   191,  272,  275,  212,  109,  -4,   -99,  -155, -165, -135, -77,
    -9,   50,   88,   100,  85,   53,   14,   -23,  -47,  -56,  -50,  -33,
    -11,  11,   27,   35,   35,   29,   19,   9,    1,    -4,   -6,   -10,
};

void micDecim_reset(struct micDecim *d)
{
    memset(d, 0, sizeof(*d));
}

void micDecim_put(struct micDecim *d, int16_t in)
{
    d->pos = (uint8_t)((d->pos + 1) % MIC_DECIM_TAPS);
    d->hist[d->pos] = in;
    d->hist[d->pos + MIC_DECIM_TAPS] = in;
}

int16_t micDecim_out(const struct micDecim *d)
{
    /* The last MIC_DECIM_TAPS samples, oldest first; the taps are
     * symmetric. |sum of taps| < 2: the sum stays within 32 bits. */
    const int16_t *x = &d->hist[d->pos + 1];
    int32_t acc = 0;

    for (unsigned i = 0; i < MIC_DECIM_TAPS; i++)
        acc += (int32_t)x[i] * taps[i];
    acc = (acc + (1 << 13)) >> 14;
    if (acc > 32767)
        acc = 32767;
    if (acc < -32768)
        acc = -32768;
    return (int16_t)acc;
}
