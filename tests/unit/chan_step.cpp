/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>
#include <string>

extern "C" {
#include "core/chan_step.h"
#include "rtx/rtx.h"
}
#include "drivers/baseband/c62_tx_power.h"

TEST_CASE("Bandwidth values of saved channels do not move", "[chanstep]")
{
    REQUIRE(BW_12_5 == 0);
    REQUIRE(BW_25 == 1);
    REQUIRE(BW_6_25 == 2);
}

TEST_CASE("FM bandwidth steps", "[chanstep]")
{
    REQUIRE(chanStep_bandwidth(BW_25, -1, true) == BW_12_5);
    REQUIRE(chanStep_bandwidth(BW_12_5, -1, true) == BW_6_25);
    REQUIRE(chanStep_bandwidth(BW_6_25, -1, true) == BW_25);
    REQUIRE(chanStep_bandwidth(BW_6_25, 1, true) == BW_12_5);
    REQUIRE(chanStep_bandwidth(BW_25, 1, true) == BW_6_25);
    /* A radio without 6.25 kHz: the two others only */
    for (int dir = -1; dir <= 1; dir += 2) {
        REQUIRE(chanStep_bandwidth(BW_25, dir, false) == BW_12_5);
        REQUIRE(chanStep_bandwidth(BW_12_5, dir, false) == BW_25);
        REQUIRE(chanStep_bandwidth(BW_6_25, dir, false) != BW_6_25);
    }
    /* 3 is not used: as 25 kHz */
    REQUIRE(chanStep_bandwidth(3, -1, true) == BW_12_5);
    REQUIRE(std::string(chanStep_bandwidthKhz(BW_12_5)) == "12.5");
    REQUIRE(std::string(chanStep_bandwidthKhz(BW_6_25)) == "6.25");
    REQUIRE(std::string(chanStep_bandwidthKhz(BW_25)) == "25");
    REQUIRE(std::string(chanStep_bandwidthKhz(3)) == "25");
}

TEST_CASE("TX power steps", "[chanstep]")
{
    REQUIRE(chanStep_power(500, 1, false) == 1000);
    REQUIRE(chanStep_power(1000, 1, false) == 2500);
    REQUIRE(chanStep_power(2500, 1, false) == 5000);
    REQUIRE(chanStep_power(5000, 1, false) == 500);
    REQUIRE(chanStep_power(500, -1, false) == 5000);
    REQUIRE(chanStep_power(1000, 1, true) == 1500);
    REQUIRE(chanStep_power(5000, -1, true) == 3500);
    /* Set by a codeplug editor, between or outside the levels */
    REQUIRE(chanStep_power(4000, 1, true) == 5000);
    REQUIRE(chanStep_power(4000, -1, true) == 3500);
    REQUIRE(chanStep_power(0, 1, true) == 500);
    REQUIRE(chanStep_power(0, -1, true) == 5000);
    REQUIRE(chanStep_power(10000, 1, true) == 500);
}

TEST_CASE("C62 PA drive", "[chanstep]")
{
    /* As before up to 5 W */
    for (uint32_t mw = 0; mw <= 5000; mw++) {
        uint32_t old = mw * mw * 100 / (5000 * 5000);
        uint64_t exact = (uint64_t) mw * mw * 100 / (5000 * 5000);

        if (old == exact)
            REQUIRE(c62_apcDuty(mw) == (old > 60 ? 60 : old));
        REQUIRE(c62_apcDuty(mw) == (exact > 60 ? 60 : exact));
    }
    /* Every level of the editor drives the PA differently */
    uint32_t mw = 500;
    do {
        uint32_t next = chanStep_power(mw, 1, true);
        if (next > mw)
            REQUIRE(c62_apcDuty(next) > c62_apcDuty(mw));
        mw = next;
    } while (mw != 500);
    REQUIRE(c62_apcDuty(500) == 1);
    REQUIRE(c62_apcDuty(1000) == 4);
    /* No wrap above 5 W */
    REQUIRE(c62_apcDuty(7000) == 60);
    REQUIRE(c62_apcDuty(0xFFFFFFFFu) == 60);
}
