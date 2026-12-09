/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>

extern "C" {
#include "core/spectrum.h"
}

TEST_CASE("Spectrum bin frequency is centred", "[spectrum]")
{
    freq_t center = 430000000;
    freq_t step = 12500;
    uint8_t n = 63;

    REQUIRE(spectrum_bin_freq(center, step, n, 31) == center);
    REQUIRE(spectrum_bin_freq(center, step, n, 30) == center - step);
    REQUIRE(spectrum_bin_freq(center, step, n, 32) == center + step);
    REQUIRE(spectrum_bin_freq(center, step, n, 0) ==
            center - (freq_t)31 * step);
    REQUIRE(spectrum_bin_freq(center, step, n, 62) ==
            center + (freq_t)31 * step);
}

TEST_CASE("Spectrum frequency stays in band limits", "[spectrum]")
{
    REQUIRE(spectrum_freq_in_limits(145000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(430000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(136000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(174000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(100000000, true, 136, 174,
                                    true, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(300000000, true, 136, 174,
                                    true, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(145000000, false, 136, 174,
                                    false, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(0, true, 136, 174,
                                    true, 400, 480) == false);
}

TEST_CASE("Spectrum column counts", "[spectrum]")
{
    REQUIRE(spectrum_bins_valid(19));
    REQUIRE(spectrum_bins_valid(39));
    REQUIRE(spectrum_bins_valid(79));
    REQUIRE(spectrum_bins_valid(0) == false);
    REQUIRE(spectrum_bins_valid(63) == false);
    REQUIRE(spectrum_bins_valid(80) == false);
    REQUIRE(spectrum_bins_valid(255) == false);

    /* Garbage from an older settings image falls back to the default. */
    REQUIRE(spectrum_bins_sanitize(0) == SPECTRUM_BINS_DEFAULT);
    REQUIRE(spectrum_bins_sanitize(0xff) == SPECTRUM_BINS_DEFAULT);
    REQUIRE(spectrum_bins_sanitize(39) == 39);

    REQUIRE(spectrum_bins_next(19, true) == 39);
    REQUIRE(spectrum_bins_next(39, true) == 79);
    REQUIRE(spectrum_bins_next(19, false) ==
            (spectrum_bins_valid(159) ? 159 : 79));
    REQUIRE(spectrum_bins_next(79, false) == 39);
    if (spectrum_bins_valid(159))
    {
        REQUIRE(spectrum_bins_next(79, true) == 159);
        REQUIRE(spectrum_bins_next(159, true) == 19);
    }
    else
    {
        REQUIRE(spectrum_bins_next(79, true) == 19);
    }
}

TEST_CASE("Spectrum column count can change", "[spectrum]")
{
    int16_t live[SPECTRUM_BINS_MAX];

    spectrum_start(430000000, 12500, 0);
    REQUIRE(spectrum_bin_count() == SPECTRUM_BINS_DEFAULT);
    spectrum_set_bins(19);
    REQUIRE(spectrum_bin_count() == 19);
    REQUIRE(spectrum_get_center() == 430000000);
    REQUIRE(spectrum_get_step() == 12500);
    spectrum_copy(live, NULL, 19);
    for (int i = 0; i < 19; i++)
        REQUIRE(live[i] == SPECTRUM_FLOOR_DBM);
    spectrum_set_bins(64);
    REQUIRE(spectrum_bin_count() == SPECTRUM_BINS_DEFAULT);
    spectrum_stop();
}
