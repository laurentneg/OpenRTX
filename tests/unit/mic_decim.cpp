/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "core/mic_decim.h"

namespace
{
/* RMS at 8 kHz of a full-scale/2 tone at f Hz sampled at 48 kHz, after
 * the decimator, against the tone's own RMS (dB) */
double gainDb(double f, bool decimate)
{
    struct micDecim d;
    micDecim_reset(&d);
    double sq = 0;
    int n = 0;
    for (int i = 0; i < 48000; i++) {
        int16_t x = (int16_t)lrint(16000.0 * sin(2 * M_PI * f * i / 48000));
        micDecim_put(&d, x);
        if (i % 6 != 0 || i < 4800)
            continue;
        double y = decimate ? micDecim_out(&d) : x;
        sq += y * y;
        n++;
    }
    double rms = sqrt(sq / n);
    return 20 * log10(rms / (16000.0 / sqrt(2.0)));
}
} // namespace

TEST_CASE("Microphone decimator keeps speech, stops what would fold in",
          "[mic][dsp]")
{
    /* Speech band flat */
    for (double f : { 300.0, 1000.0, 2000.0, 3000.0, 3300.0 }) {
        INFO("f " << f);
        REQUIRE(fabs(gainDb(f, true)) < 0.2);
    }
    /* What one sample in six folds into the band is gone */
    for (double f : { 4700.0, 6000.0, 9000.0, 12500.0, 17000.0, 23000.0 }) {
        INFO("f " << f);
        REQUIRE(gainDb(f, true) < -55);
        /* without the low-pass it came through whole */
        REQUIRE(gainDb(f, false) > -1);
    }
}

TEST_CASE("Microphone decimator: DC through, full scale without wrap",
          "[mic][dsp]")
{
    struct micDecim d;
    micDecim_reset(&d);
    for (int i = 0; i < 200; i++)
        micDecim_put(&d, 1000);
    REQUIRE(abs(micDecim_out(&d) - 1000) <= 1);

    /* A full-scale square wave: the overshoot is clipped, never wraps */
    micDecim_reset(&d);
    int16_t lo = 0, hi = 0;
    for (int i = 0; i < 4800; i++) {
        micDecim_put(&d, ((i / 24) & 1) ? 32767 : -32768);
        int16_t y = micDecim_out(&d);
        if (i > 200) {
            lo = std::min(lo, y);
            hi = std::max(hi, y);
        }
    }
    REQUIRE(hi > 30000);
    REQUIRE(lo < -30000);
}
