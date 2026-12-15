/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>

extern "C" {
#include "core/chan_plans.h"
}

TEST_CASE("Marine channels on the coast side", "[chanplan]")
{
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 16) == 156800000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 6) == 156300000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 1) == 160650000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 28) == 162000000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 60) == 160625000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 72) == 156625000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 88) == 157425000u);
    REQUIRE(chanPlan_freq(CHPLAN_MARINE, 40) == 0);
    REQUIRE(chanPlan_step(CHPLAN_MARINE, 28, 1) == 60);
    REQUIRE(chanPlan_step(CHPLAN_MARINE, 60, -1) == 28);
    REQUIRE(chanPlan_step(CHPLAN_MARINE, 88, 1) == 1);
}

TEST_CASE("PMR446 and CB channels", "[chanplan]")
{
    uint16_t c = 0;

    REQUIRE(chanPlan_freq(CHPLAN_PMR446, 1) == 446006250u);
    REQUIRE(chanPlan_freq(CHPLAN_PMR446, 16) == 446193750u);
    REQUIRE(chanPlan_freq(CHPLAN_PMR446, 17) == 0);
    REQUIRE(chanPlan_freq(CHPLAN_CB, 1) == 26965000u);
    REQUIRE(chanPlan_freq(CHPLAN_CB, 19) == 27185000u);
    REQUIRE(chanPlan_freq(CHPLAN_CB, 23) == 27255000u);
    REQUIRE(chanPlan_freq(CHPLAN_CB, 40) == 27405000u);
    REQUIRE(chanPlan_fromFreq(CHPLAN_CB, 27235000u, &c));
    REQUIRE(c == 24);
    REQUIRE(chanPlan_step(CHPLAN_PMR446, 1, -1) == 16);
    REQUIRE(chanPlan_step(CHPLAN_CB, 35, 10) == 5);
    REQUIRE(chanPlan_extended(CHPLAN_CB));
    REQUIRE(!chanPlan_extended(CHPLAN_PMR446));
}
