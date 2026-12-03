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
