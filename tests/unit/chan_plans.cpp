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

TEST_CASE("Channel plan lists for the VFO scan", "[chanplan][scan]")
{
    uint16_t i = 0;

    REQUIRE(chanPlan_count(CHPLAN_OFF) == 0);
    REQUIRE(chanPlan_count(CHPLAN_MARINE) == 57);
    REQUIRE(chanPlan_count(CHPLAN_PMR446) == 16);
    REQUIRE(chanPlan_count(CHPLAN_CB) == 40);

    /* Marine: 1 to 28, then 60 to 88, nothing in between */
    REQUIRE(chanPlan_at(CHPLAN_MARINE, 0) == 1);
    REQUIRE(chanPlan_at(CHPLAN_MARINE, 27) == 28);
    REQUIRE(chanPlan_at(CHPLAN_MARINE, 28) == 60);
    REQUIRE(chanPlan_at(CHPLAN_MARINE, 56) == 88);
    REQUIRE(chanPlan_at(CHPLAN_MARINE, 57) == 0);
    REQUIRE(chanPlan_index(CHPLAN_MARINE, 16, &i));
    REQUIRE(i == 15);
    REQUIRE(chanPlan_index(CHPLAN_MARINE, 60, &i));
    REQUIRE(i == 28);
    REQUIRE(!chanPlan_index(CHPLAN_MARINE, 40, &i));
    REQUIRE(!chanPlan_index(CHPLAN_OFF, 1, &i));

    /* Every position is a channel of the plan, and back */
    for (uint8_t p = CHPLAN_MARINE; p < CHPLAN_NUM; p++) {
        for (uint16_t k = 0; k < chanPlan_count(p); k++) {
            uint16_t c = chanPlan_at(p, k);
            uint16_t back = 0xffff;
            uint16_t c2 = 0;

            REQUIRE(c != 0);
            REQUIRE(chanPlan_freq(p, c) != 0);
            REQUIRE(chanPlan_index(p, c, &back));
            REQUIRE(back == k);
            REQUIRE(chanPlan_fromFreq(p, chanPlan_freq(p, c), &c2));
            REQUIRE(c2 == c);
            /* The next position is the next channel up, the last wraps */
            REQUIRE(chanPlan_at(p, (uint16_t)((k + 1) % chanPlan_count(p)))
                    == chanPlan_step(p, c, 1));
        }
    }
}
