/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Battery charge of the C62 (core/battery.c): two Li-ion cells on a discharge
 * curve, and the low-pass filter of the voltage.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstdint>

extern "C" {
#include "core/battery.h"
}

TEST_CASE("Charge follows the Li-ion curve", "[battery]")
{
    REQUIRE(battery_getCharge(0) == 0);
    REQUIRE(battery_getCharge(6000) == 0);
    REQUIRE(battery_getCharge(6010) == 1);
    REQUIRE(battery_getCharge(6400) == 4);
    REQUIRE(battery_getCharge(7560) == 50);
    REQUIRE(battery_getCharge(8260) == 100);
    REQUIRE(battery_getCharge(8400) == 100);
    REQUIRE(battery_getCharge(65535) == 100);
}

TEST_CASE("Charge never goes down when the voltage goes up", "[battery]")
{
    uint8_t last = 0;

    for (uint16_t mv = 5500; mv < 9000; mv++) {
        uint8_t pct = battery_getCharge(mv);

        REQUIRE(pct >= last);
        REQUIRE(pct <= 100);
        last = pct;
    }
}

TEST_CASE("Filter settles on the reading from both sides", "[battery]")
{
    for (uint16_t from : { 6000, 9000 }) {
        uint32_t acc = (uint32_t)from << 8;
        uint16_t out = 0;

        for (int i = 0; i < 1000; i++)
            out = battery_filter(&acc, 8390);

        REQUIRE(out == 8390);
    }
}

TEST_CASE("Filter takes about 5 s at 10 Hz", "[battery]")
{
    uint32_t acc = 7000u << 8;
    uint16_t out = 0;

    for (int i = 0; i < 50; i++)
        out = battery_filter(&acc, 8000);

    REQUIRE(out > 7600);
    REQUIRE(out < 7670);
}
