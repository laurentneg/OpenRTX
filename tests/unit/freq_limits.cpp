/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>

extern "C" {
#include "core/freq_limits.h"
#include "core/freq_step.h"
}

TEST_CASE("Narrow RX is airband plus the amateur windows", "[freq]")
{
    REQUIRE(freq_rx_allowed(118000000, false));
    REQUIRE(freq_rx_allowed(136999999, false));
    REQUIRE(freq_rx_allowed(137000000, false));
    REQUIRE(freq_rx_allowed(174000000, false));
    REQUIRE(freq_rx_allowed(400000000, false));
    REQUIRE(freq_rx_allowed(480000000, false));
    REQUIRE_FALSE(freq_rx_allowed(117999999, false));
    REQUIRE_FALSE(freq_rx_allowed(175000000, false));
    REQUIRE_FALSE(freq_rx_allowed(399999999, false));
    REQUIRE_FALSE(freq_rx_allowed(480000001, false));
    REQUIRE_FALSE(freq_rx_allowed(18000000, false));
    REQUIRE_FALSE(freq_rx_allowed(850000000, false));
}

TEST_CASE("Extended RX covers both BK4819 ranges and skips the gap", "[freq]")
{
    REQUIRE(freq_rx_allowed(18000000, true));
    REQUIRE(freq_rx_allowed(620000000, true));
    REQUIRE(freq_rx_allowed(840000000, true));
    REQUIRE(freq_rx_allowed(1300000000, true));
    REQUIRE_FALSE(freq_rx_allowed(17999999, true));
    REQUIRE_FALSE(freq_rx_allowed(620000001, true));
    REQUIRE_FALSE(freq_rx_allowed(839999999, true));
    REQUIRE_FALSE(freq_rx_allowed(1300000001, true));
}

TEST_CASE("VFO step jumps the synthesizer gap", "[freq]")
{
    REQUIRE(freq_rx_step(620000000, 12500, true) == 840000000);
    REQUIRE(freq_rx_step(840000000, -12500, true) == 620000000);
    REQUIRE(freq_rx_step(619000000, 12500, true) == 619012500);
    REQUIRE(freq_rx_step(600000000, 100000000, true) == 840000000);
    REQUIRE(freq_rx_step(900000000, -100000000, true) == 620000000);
    REQUIRE(freq_rx_step(500000000, 400000000, true) == 900000000);
    REQUIRE(freq_rx_step(900000000, -400000000, true) == 500000000);
    REQUIRE(freq_rx_step(620000000, 12500, false) == 620012500);
}

TEST_CASE("Airband is 118 MHz up to but not including 137 MHz", "[freq]")
{
    REQUIRE(freq_is_airband(118000000));
    REQUIRE(freq_is_airband(136999999));
    REQUIRE_FALSE(freq_is_airband(117999999));
    REQUIRE_FALSE(freq_is_airband(137000000));
}

TEST_CASE("TX stays in the amateur windows and AM never transmits", "[freq]")
{
    REQUIRE(freq_tx_allowed(136000000));
    REQUIRE(freq_tx_allowed(174000000));
    REQUIRE(freq_tx_allowed(400000000));
    REQUIRE(freq_tx_allowed(480000000));
    REQUIRE_FALSE(freq_tx_allowed(135999999));
    REQUIRE_FALSE(freq_tx_allowed(175000000));
    REQUIRE_FALSE(freq_tx_allowed(118000000));
    REQUIRE_FALSE(freq_tx_allowed(399999999));
    REQUIRE_FALSE(freq_tx_allowed(600000000));

    REQUIRE(freq_tx_permitted(145000000, false));
    REQUIRE(freq_tx_permitted(430000000, false));
    REQUIRE_FALSE(freq_tx_permitted(145000000, true));
    REQUIRE_FALSE(freq_tx_permitted(430000000, true));
    REQUIRE_FALSE(freq_tx_permitted(125000000, false));
    REQUIRE_FALSE(freq_tx_permitted(125000000, true));

    REQUIRE(freq_mode_tx_allowed(1)); /* FM */
    REQUIRE(freq_mode_tx_allowed(3)); /* M17 */
    REQUIRE_FALSE(freq_mode_tx_allowed(4)); /* TETRA */
    REQUIRE_FALSE(freq_mode_tx_allowed(5)); /* AM */
    REQUIRE(freq_mode_tx_allowed(6)); /* D-STAR */
    REQUIRE_FALSE(freq_mode_tx_allowed(9)); /* USB */
    REQUIRE_FALSE(freq_mode_tx_allowed(10)); /* LSB */
}

TEST_CASE("Extended entry uses eight keypad digits", "[freq]")
{
    REQUIRE(freq_entry_digits(false) == 7);
    REQUIRE(freq_entry_digits(true) == 8);
}

TEST_CASE("The 8.33 kHz step stays on the airband channels", "[freq]")
{
    const uint32_t step = FREQ_STEP_8K33;
    uint32_t f = 118000000;

    f += freq_step_delta(step, f, 1);
    REQUIRE(f == 118008333);
    f += freq_step_delta(step, f, 1);
    REQUIRE(f == 118016667);
    f += freq_step_delta(step, f, 1);
    REQUIRE(f == 118025000);

    /* Up to 137 MHz and back: no drift */
    for (int i = 3; i < 2280; i++)
        f += freq_step_delta(step, f, 1);
    REQUIRE(f == 137000000);
    for (int i = 0; i < 2280; i++)
        f += freq_step_delta(step, f, -1);
    REQUIRE(f == 118000000);
}

TEST_CASE("The 8.33 kHz step puts other frequencies on the grid", "[freq]")
{
    const uint32_t step = FREQ_STEP_8K33;

    /* Between two channels: the next one each way */
    REQUIRE(118012500 + freq_step_delta(step, 118012500, 1) == 118016667);
    REQUIRE(118012500 + freq_step_delta(step, 118012500, -1) == 118008333);
    /* Typed with four decimals: already on the channel */
    REQUIRE(118008300 + freq_step_delta(step, 118008300, 1) == 118016667);
    REQUIRE(118016700 + freq_step_delta(step, 118016700, 1) == 118025000);
    REQUIRE(118016700 + freq_step_delta(step, 118016700, -1) == 118008333);

    REQUIRE(freq_step_snap(step, 118012400) == 118008333);
    REQUIRE(freq_step_snap(step, 118012600) == 118016667);
}

TEST_CASE("Steps of 8.33 kHz are counted without rounding errors", "[freq]")
{
    const uint32_t step = FREQ_STEP_8K33;
    int32_t n = 0;

    REQUIRE(freq_step_span(step, 3) == 25000);
    REQUIRE(freq_step_span(step, -3) == -25000);
    REQUIRE(freq_step_span(step, 2280) == 19000000);
    for (int32_t k = 0; k < 65535; k++)
    {
        uint32_t span = (uint32_t)freq_step_span(step, k);

        if (freq_step_fit(step, span) != (uint32_t)k ||
            (k > 0 && freq_step_fit(step, span - 1) != (uint32_t)k - 1))
            FAIL("count wrong at " << k);
        /* Between two rounded channels the move may be 1 Hz off */
        for (int64_t e = -1; e <= 1; e++)
            if (!freq_step_count(step, (int64_t)span + e, &n) || n != k)
                if (k > 0)
                    FAIL("move wrong at " << k);
    }
    REQUIRE(freq_step_count(step, -8334, &n));
    REQUIRE(n == -1);
    REQUIRE_FALSE(freq_step_count(step, 4000, &n));
}

TEST_CASE("The other steps are unchanged", "[freq]")
{
    int32_t n = 0;

    REQUIRE(freq_step_delta(12500, 446006250, 1) == 12500);
    REQUIRE(freq_step_delta(6250, 446006250, -1) == -6250);
    REQUIRE(freq_step_span(12500, -4) == -50000);
    REQUIRE(freq_step_fit(12500, 24999) == 1);
    REQUIRE(freq_step_snap(12500, 145506250) == 145512500);
    REQUIRE(freq_step_count(12500, -25000, &n));
    REQUIRE(n == -2);
    REQUIRE_FALSE(freq_step_count(12500, 12501, &n));
}
