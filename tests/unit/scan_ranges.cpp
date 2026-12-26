/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <vector>

extern "C" {
#include "core/freq_limits.h"
#include "core/freq_step.h"
#include "core/scan_fsm.h"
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

/* The 16 channels of PMR446: 446.00625 to 446.19375 MHz by 12.5 kHz. */
static const uint32_t PMR_FIRST = 446006250u;

static int pmrChannelsIn(const struct scanVfoList &l)
{
    int found = 0;

    for (uint32_t c = 0; c < 16; c++) {
        uint32_t ch = PMR_FIRST + c * 12500u;

        if (ch >= l.lo && (ch - l.lo) % l.step == 0
            && (ch - l.lo) / l.step < l.total)
            found++;
    }
    return found;
}

static uint32_t hzOf(const struct scanVfoList &l, uint32_t e)
{
    return l.lo + e * l.step;
}

TEST_CASE("Scan list: None counts its steps from the VFO", "[scan][ranges]")
{
    struct scanVfoList l;

    for (bool ext : { false, true }) {
        for (uint32_t c = 0; c < 16; c++) {
            uint32_t f = PMR_FIRST + c * 12500u;

            scan_range_list(&l, NULL, f, 12500u, freq_rx_allowed, ext);
            REQUIRE(pmrChannelsIn(l) == 16);
            REQUIRE(hzOf(l, l.first) == f + 12500u);
        }
    }
}

TEST_CASE("Scan list: a VFO on the grid scans as before", "[scan][ranges]")
{
    struct scanVfoList l;

    scan_range_list(&l, NULL, 145500000u, 12500u, freq_rx_allowed, false);
    REQUIRE(l.lo == 118000000u);
    REQUIRE(hzOf(l, l.total - 1u) == 174000000u);
    REQUIRE(hzOf(l, l.first) == 145512500u);
}

TEST_CASE("Scan list: whole turns without drift, in the band",
          "[scan][ranges]")
{
    struct scanVfoList l;
    scanFsm_t f;

    scan_range_list(&l, NULL, PMR_FIRST, 12500u, freq_rx_allowed, false);
    scan_fsm_start(&f, l.total, l.first, 5000, false, 0);
    for (bool down : { false, true }) {
        std::vector<bool> seen(l.total, false);

        scan_fsm_set_down(&f, down);
        for (uint32_t k = 0; k < l.total; k++) {
            uint16_t e = scan_fsm_entry(&f, l.first, k);

            REQUIRE(e < l.total);
            REQUIRE(!seen[e]);
            seen[e] = true;
            REQUIRE(freq_rx_allowed(hzOf(l, e), false));
            REQUIRE(hzOf(l, e) % 12500u == 6250u);
        }
        REQUIRE(scan_fsm_entry(&f, l.first, l.total) == l.first);
    }
    /* No entry left out at either end */
    REQUIRE(!freq_rx_allowed(hzOf(l, l.total), false));
    REQUIRE(!freq_rx_allowed(l.lo - l.step, false));

    /* The VFO on the top edge: next is the bottom of the band */
    scan_range_list(&l, NULL, 480000000u, 12500u, freq_rx_allowed, false);
    REQUIRE(hzOf(l, l.total - 1u) == 480000000u);
    REQUIRE(l.first == 0);
}

TEST_CASE("Scan list: held, excluded and shown on the VFO's steps",
          "[scan][ranges]")
{
    struct scanVfoList l;
    scanFsm_t f;
    scanInput_t in = {};

    scan_range_list(&l, NULL, PMR_FIRST, 12500u, freq_rx_allowed, false);
    scan_fsm_start(&f, l.total, l.first, 5000, false, 0);
    in.batch_done = true;
    in.batch_len = 16;
    in.hit = l.first + 2;               /* channel 4 */
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    in = {};
    in.now = 100;
    in.active = true;
    in.hit = -1;
    scan_fsm_step(&f, &in);
    REQUIRE(f.phase == SCAN_HOLD);
    REQUIRE(hzOf(l, f.cur) == PMR_FIRST + 3 * 12500u);
    REQUIRE(hzOf(l, scan_fsm_bar(&f, 100)) == PMR_FIRST + 3 * 12500u);
    /* # excludes that channel, the scan goes on with the next one */
    REQUIRE(scan_fsm_next(&f, true) == SCAN_ACT_SWEEP);
    REQUIRE(scan_fsm_skipped(&f, l.first + 2));
    REQUIRE(!scan_fsm_skipped(&f, l.first + 1));
    REQUIRE(!scan_fsm_skipped(&f, l.first + 3));
    REQUIRE(hzOf(l, f.next) == PMR_FIRST + 4 * 12500u);
}

TEST_CASE("Scan list: a range starts from its own low edge",
          "[scan][ranges]")
{
    scanRangeTable_t t;
    struct scanVfoList l;
    scanRange_t own = {};

    scan_ranges_defaults(&t);
    for (uint32_t f : { 145500000u, 446000000u, 446100000u, 476000000u }) {
        for (uint32_t step : { 5000u, 12500u, 25000u }) {
            scan_range_list(&l, &t.r[3], f, step, freq_rx_allowed, false);
            REQUIRE(l.lo == PMR_FIRST);
            REQUIRE(l.step == 12500u);
            REQUIRE(l.total == 16);
            REQUIRE(pmrChannelsIn(l) == 16);
        }
    }

    /* Edited or saved range, without a step: the VFO's, from its edge */
    own.used = 1;
    own.lo = PMR_FIRST;
    own.hi = 446200000u;
    scan_range_list(&l, &own, 145512345u, 12500u, freq_rx_allowed, false);
    REQUIRE(l.lo == PMR_FIRST);
    REQUIRE(l.total == 16);
    REQUIRE(l.first == 0);
}

TEST_CASE("Scan list: both sides of the VFO when the band is too long",
          "[scan][ranges]")
{
    struct scanVfoList l;

    /* 18-620 MHz in 6.25 kHz: 96320 steps, more than a list holds */
    scan_range_list(&l, NULL, PMR_FIRST, 6250u, freq_rx_allowed, true);
    REQUIRE(l.total == 65535);
    REQUIRE(pmrChannelsIn(l) == 16);
    REQUIRE(hzOf(l, l.first) == PMR_FIRST + 6250u);
}

TEST_CASE("Scan list: 8.33 kHz entries are the airband channels",
          "[scan][ranges]")
{
    struct scanVfoList l;
    scanRange_t air = {};

    air.used = 1;
    air.lo = 118000000u;
    air.hi = 137000000u;
    air.step = FREQ_STEP_8K33;
    scan_range_list(&l, &air, 118008333u, 12500u, freq_rx_allowed, false);
    REQUIRE(l.total == 2281);
    REQUIRE(l.first == 2);
    REQUIRE(l.lo + freq_step_span(l.step, 1) == 118008333u);
    REQUIRE(l.lo + freq_step_span(l.step, 2) == 118016667u);
    REQUIRE(l.lo + freq_step_span(l.step, 2280) == 137000000u);

    /* None: the VFO is an entry, the next one is a step above it */
    scan_range_list(&l, NULL, 121500000u, FREQ_STEP_8K33, freq_rx_allowed,
                    false);
    REQUIRE(l.lo == 118000000u);
    REQUIRE(l.total == 6721);           /* 118-174 MHz */
    REQUIRE(l.lo + freq_step_span(l.step, l.first - 1) == 121500000u);
    REQUIRE(l.lo + freq_step_span(l.step, l.total - 1) == 174000000u);
}
