/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>

extern "C" {
#include "core/scan_ranges.h"
}

TEST_CASE("Scan ranges: presets", "[scan][ranges]")
{
    scanRangeTable_t t;
    char buf[16];

    REQUIRE(sizeof(scanRange_t) == 24);
    REQUIRE(sizeof(scanRangeTable_t) == 388);
    scan_ranges_defaults(&t);
    REQUIRE(t.flags == SCAN_RANGES_VALID);
    REQUIRE(t.def == 0);
    REQUIRE(scan_ranges_count(&t) == 5);
    scan_range_label(&t.r[4], buf, sizeof(buf));
    REQUIRE(std::strcmp(buf, "Marine VHF") == 0);   /* 10 characters */
    REQUIRE(t.r[2].lo == 118000000u);
    REQUIRE(t.r[2].hi == 137000000u);
    for (int i = 0; i < 5; i++)
        REQUIRE(scan_range_ok(&t.r[i]));
}

TEST_CASE("Scan ranges: rows and slots", "[scan][ranges]")
{
    scanRangeTable_t t;

    scan_ranges_defaults(&t);
    t.r[1].used = 0;                    /* 70 cm deleted */
    REQUIRE(scan_ranges_count(&t) == 4);
    REQUIRE(scan_ranges_slot_at(&t, 0) == 0);
    REQUIRE(scan_ranges_slot_at(&t, 1) == 2);
    REQUIRE(scan_ranges_slot_at(&t, 4) == SCAN_RANGE_MAX);
    REQUIRE(scan_ranges_row_of(&t, 2) == 1);
    REQUIRE(scan_ranges_free_slot(&t) == 1);
}

TEST_CASE("Scan ranges: P1/P2 cycle, None included", "[scan][ranges]")
{
    scanRangeTable_t t;

    scan_ranges_defaults(&t);
    t.r[1].used = 0;
    /* None -> 2 m -> Air (70 cm deleted) */
    REQUIRE(scan_ranges_cycle(&t, 0, true) == 1);
    REQUIRE(scan_ranges_cycle(&t, 1, true) == 3);
    /* Marine VHF -> None, and back */
    REQUIRE(scan_ranges_cycle(&t, 5, true) == 0);
    REQUIRE(scan_ranges_cycle(&t, 0, false) == 5);
    /* An empty range is skipped */
    t.r[2].hi = t.r[2].lo;
    REQUIRE(scan_ranges_cycle(&t, 1, true) == 4);
}

TEST_CASE("Scan ranges: entries", "[scan][ranges]")
{
    REQUIRE(scan_range_entries(144000000u, 146000000u, 12500u) == 161);
    REQUIRE(scan_range_entries(446006250u, 446193750u, 12500u) == 16);
    REQUIRE(scan_range_entries(146000000u, 144000000u, 12500u) == 0);
    REQUIRE(scan_range_entries(100000000u, 500000000u, 1000u) == 65535);
}
