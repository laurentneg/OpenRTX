/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <vector>

extern "C" {
#include "core/scan.h"
}

static const int16_t DV_MARGIN = SCAN_DV_FLOOR_MARGIN_DB;
static const int16_t DV_LOWEST = SCAN_DV_LOWEST_DBM;
static const int16_t DV_DEFAULT = SCAN_DV_DEFAULT_DBM;

static scanInput_t quiet(long long now)
{
    scanInput_t in = {};

    in.now = now;
    in.hit = -1;
    return in;
}

static scanInput_t batch(long long now, uint16_t len, int hit)
{
    scanInput_t in = quiet(now);

    in.batch_done = true;
    in.batch_len = len;
    in.hit = hit;
    return in;
}

TEST_CASE("Scan sweeps the list in batches and wraps", "[scan]")
{
    scanFsm_t f;

    REQUIRE(scan_fsm_start(&f, 10, 7, 5000, false, 0) == SCAN_ACT_SWEEP);
    REQUIRE(f.phase == SCAN_SWEEP);
    REQUIRE(f.next == 7);

    /* Nothing measured yet: wait. */
    scanInput_t in = quiet(10);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);

    in = batch(20, 4, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE(f.next == 1);               /* 7 + 4 wraps to 1 */

    REQUIRE(scan_fsm_start(&f, 0, 0, 5000, false, 0) == SCAN_ACT_NONE);
}

TEST_CASE("Scan stops on a valid signal, resumes after the silence",
          "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 5000, false, 0);
    f.confirm_ms = 150;

    scanInput_t in = batch(100, 8, 3);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.phase == SCAN_CONFIRM);
    REQUIRE(f.cur == 3);
    REQUIRE(f.next == 4);

    /* Signal confirmed: hold while it lasts. */
    in = quiet(150);
    in.active = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    REQUIRE(f.phase == SCAN_HOLD);
    in.now = 3000;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);

    /* Quiet, but not for 5 s yet. */
    in = quiet(7999);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    REQUIRE(f.phase == SCAN_HOLD);
    in = quiet(8000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE(f.phase == SCAN_SWEEP);
    REQUIRE(f.next == 4);
}

TEST_CASE("Scan goes on when the confirmation fails", "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 5000, false, 0);
    f.confirm_ms = 600;

    scanInput_t in = batch(0, 8, 5);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    in = quiet(599);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(600);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE(f.next == 6);
}

TEST_CASE("Carrier-only scan holds without confirmation", "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 2000, true, 0);
    scanInput_t in = batch(0, 8, 2);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.phase == SCAN_HOLD);
}

TEST_CASE("PTT during the sweep goes home, then the sweep resumes",
          "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 5000, false, 0);
    scanInput_t in = quiet(100);
    in.ptt = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_HOME);
    REQUIRE(f.phase == SCAN_PAUSE);

    /* Still talking: the silence starts at the release. */
    in.now = 4000;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(8999);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(9000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
}

TEST_CASE("PTT on a held channel keeps it", "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 5000, true, 0);
    scanInput_t in = batch(0, 8, 1);
    scan_fsm_step(&f, &in);
    REQUIRE(f.phase == SCAN_HOLD);

    in = quiet(4000);
    in.ptt = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    REQUIRE(f.phase == SCAN_HOLD);
    in = quiet(8999);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(9000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
}

TEST_CASE("Resume never: the scan stays on the channel", "[scan]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 8, 0, 0, true, 0);
    scanInput_t in = batch(0, 8, 1);
    scan_fsm_step(&f, &in);
    in = quiet(1000000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    REQUIRE(f.phase == SCAN_HOLD);
}

TEST_CASE("Nuisance skip excludes a channel until the scan stops",
          "[scan]")
{
    scanFsm_t f;
    const int16_t dbm[4] = { -130, -60, -130, -60 };

    scan_fsm_start(&f, 4, 0, 5000, true, 0);
    REQUIRE(scan_fsm_pick(&f, dbm, 4, 0, -100) == 1);

    scanInput_t in = batch(0, 4, 1);
    scan_fsm_step(&f, &in);
    REQUIRE(scan_fsm_next(&f, true) == SCAN_ACT_SWEEP);
    REQUIRE(scan_fsm_skipped(&f, 1));
    REQUIRE(scan_fsm_pick(&f, dbm, 4, 0, -100) == 3);

    /* Batch slots wrap around the list. */
    const int16_t wrapped[3] = { -130, -130, -60 };
    REQUIRE(scan_fsm_pick(&f, wrapped, 3, 2, -100) == 0);

    /* Next without excluding, and nothing to skip while sweeping. */
    REQUIRE(scan_fsm_next(&f, false) == SCAN_ACT_NONE);

    scan_fsm_start(&f, 4, 0, 5000, true, 0);
    REQUIRE_FALSE(scan_fsm_skipped(&f, 1));
}

static void dual_start(scanFsm_t *f, bool carrier_only, uint32_t resume)
{
    scan_fsm_start(f, 40, 0, resume, carrier_only, 0);
    scan_fsm_set_dual(f, 150, 1000);
    f->confirm_ms = 150;
}

static scanInput_t w_batch(long long now, uint16_t len, int hit)
{
    scanInput_t in = batch(now, len, hit);

    in.w_hit = true;
    return in;
}

TEST_CASE("Dual watch: the other side, quiet, does not slow the sweep",
          "[scan][dual]")
{
    scanFsm_t f;

    dual_start(&f, false, 5000);
    scanInput_t in = batch(100, 16, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE_FALSE(f.watching);
    REQUIRE(f.next == 16);
    in = batch(150, 16, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE(f.next == 32);
}

TEST_CASE("Dual watch: the other side over its threshold gets a window",
          "[scan][dual]")
{
    scanFsm_t f;

    dual_start(&f, false, 5000);
    scanInput_t in = w_batch(100, 16, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);
    REQUIRE(f.watching);
    REQUIRE(f.next == 16);

    /* Quiet other side: back to the scan after the window. */
    in = quiet(249);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(250);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_UNWATCH);
    REQUIRE_FALSE(f.watching);
    REQUIRE(f.phase == SCAN_SWEEP);

    /* A hit goes straight to the candidate, before the other side. */
    in = w_batch(400, 16, 20);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.phase == SCAN_CONFIRM);
    REQUIRE_FALSE(f.watching);
}

TEST_CASE("Dual watch: the other side keeps the receiver while active",
          "[scan][dual]")
{
    scanFsm_t f;

    dual_start(&f, false, 5000);
    scanInput_t in = w_batch(0, 16, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);

    in = quiet(100);
    in.w_active = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in.now = 20000;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);

    /* Then the dual-watch hold time after the last activity. */
    in = quiet(20999);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(21000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_UNWATCH);
}

TEST_CASE("Dual watch: a quiet held channel lets the other side be "
          "checked", "[scan][dual]")
{
    scanFsm_t f;

    dual_start(&f, true, 5000);
    scanInput_t in = batch(0, 16, 3);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.phase == SCAN_HOLD);

    /* Activity on the held channel: no window. */
    in = quiet(2000);
    in.active = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(2999);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(3000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);
    in = quiet(3150);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_UNWATCH);
    REQUIRE(f.phase == SCAN_HOLD);

    /* Next window one hold time after coming back. */
    in = quiet(4149);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_NONE);
    in = quiet(4150);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);

    /* Resume is due during the window: it waits for the way back. */
    in = quiet(7000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_UNWATCH);
    in = quiet(7025);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
}

TEST_CASE("Dual watch: PTT during a window", "[scan][dual]")
{
    scanFsm_t f;

    /* From the sweep: back to the starting channel. */
    dual_start(&f, false, 5000);
    scanInput_t in = w_batch(0, 16, -1);
    scan_fsm_step(&f, &in);
    in = quiet(50);
    in.ptt = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_HOME);
    REQUIRE(f.phase == SCAN_PAUSE);
    REQUIRE_FALSE(f.watching);

    /* From a held channel: back to it, still held. */
    dual_start(&f, true, 5000);
    in = batch(0, 16, 3);
    scan_fsm_step(&f, &in);
    in = quiet(1000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);
    in = quiet(1050);
    in.ptt = true;
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_UNWATCH);
    REQUIRE(f.phase == SCAN_HOLD);
    REQUIRE(f.cur == 3);
}

TEST_CASE("Dual watch: the scan stopped for good still checks the other "
          "side", "[scan][dual]")
{
    scanFsm_t f;

    dual_start(&f, true, 0);
    scanInput_t in = batch(0, 16, 3);
    scan_fsm_step(&f, &in);
    in = quiet(60000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_WATCH);

    /* Next during a window drops the window. */
    REQUIRE(scan_fsm_next(&f, false) == SCAN_ACT_SWEEP);
    REQUIRE_FALSE(f.watching);
}

TEST_CASE("Digital threshold without a floor", "[scan][dv]")
{
    /* min(FM threshold, -118) */
    REQUIRE(scan_fsm_dv_threshold(-109, false, 0, DV_MARGIN, DV_LOWEST,
                                  DV_DEFAULT) == -118);
    REQUIRE(scan_fsm_dv_threshold(-126, false, 0, DV_MARGIN, DV_LOWEST,
                                  DV_DEFAULT) == -126);
}

TEST_CASE("Digital threshold from the floor, within its bounds",
          "[scan][dv]")
{
    /* floor + 6 */
    REQUIRE(scan_fsm_dv_threshold(-109, true, -124, DV_MARGIN, DV_LOWEST,
                                  DV_DEFAULT) == -118);
    /* never below -122 */
    REQUIRE(scan_fsm_dv_threshold(-109, true, -135, DV_MARGIN, DV_LOWEST,
                                  DV_DEFAULT) == -122);
    /* never above the FM threshold */
    REQUIRE(scan_fsm_dv_threshold(-109, true, -100, DV_MARGIN, DV_LOWEST,
                                  DV_DEFAULT) == -109);
}

TEST_CASE("Noise floor of a batch", "[scan][dv]")
{
    scanFsm_t f;
    int16_t fl = 0;
    const int16_t dbm[8] = { -60, -125, -124, -126, -123, -70, -127, -122 };

    scan_fsm_start(&f, 8, 0, 5000, false, 0);
    /* Sorted: -127 -126 -125 -124 -123 -122 -70 -60; a quarter: -125. */
    REQUIRE(scan_fsm_floor(&f, dbm, 8, 0, 4, &fl));
    REQUIRE(fl == -125);

    /* Too few readings: no estimate. */
    REQUIRE_FALSE(scan_fsm_floor(&f, dbm, 3, 0, 4, &fl));

    /* Excluded entries do not count. */
    f.skip[0] = 0x3f; /* entries 0..5 */
    REQUIRE_FALSE(scan_fsm_floor(&f, dbm, 8, 0, 4, &fl));
}

TEST_CASE("Weak digital channel is picked under the FM threshold",
          "[scan][dv]")
{
    scanFsm_t f;
    /* Slot 1: a C4FM signal at -114 dBm, below the FM level (-109). */
    const int16_t dbm[4] = { -126, -114, -125, -124 };
    const int16_t fm_only[4] = { -109, -109, -109, -109 };
    int16_t fl = 0;
    int16_t thr[4];

    scan_fsm_start(&f, 4, 0, 5000, false, 0);
    REQUIRE(scan_fsm_pick(&f, dbm, 4, 0, -109) == -1);
    REQUIRE(scan_fsm_pick_each(&f, dbm, 4, 0, fm_only) == -1);

    REQUIRE(scan_fsm_floor(&f, dbm, 4, 0, 4, &fl));
    REQUIRE(fl == -125);
    thr[0] = -109;  /* FM */
    thr[1] = scan_fsm_dv_threshold(-109, true, fl, DV_MARGIN, DV_LOWEST,
                                   DV_DEFAULT);
    thr[2] = thr[1];
    thr[3] = -109;
    REQUIRE(thr[1] == -119);
    REQUIRE(scan_fsm_pick_each(&f, dbm, 4, 0, thr) == 1);

    /* An FM channel at the same level is still passed over. */
    thr[1] = -109;
    REQUIRE(scan_fsm_pick_each(&f, dbm, 4, 0, thr) == -1);
}

TEST_CASE("Long VFO list: no cap, exclusions past the bitmap",
          "[scan][range]")
{
    scanFsm_t f;
    scanInput_t in;

    /* 400 to 480 MHz in 12.5 kHz steps */
    REQUIRE(scan_fsm_start(&f, 6401, 6400, 5000, true, 0) == SCAN_ACT_SWEEP);
    REQUIRE(f.total == 6401);
    REQUIRE(f.next == 6400);

    /* A carrier on entry 5000: held, then P2 excludes it. */
    in = batch(10, 16, 5000);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.cur == 5000);
    REQUIRE(scan_fsm_next(&f, true) == SCAN_ACT_SWEEP);
    REQUIRE(scan_fsm_skipped(&f, 5000));
    REQUIRE_FALSE(scan_fsm_skipped(&f, 5001));

    /* Excluded entries past the bitmap are not picked. */
    const int16_t dbm[2] = { -50, -50 };
    REQUIRE(scan_fsm_pick(&f, dbm, 2, 5000, -100) == 5001);
}

TEST_CASE("Scan sweeps down after a Down press", "[scan]")
{
    scanFsm_t f;

    REQUIRE(scan_fsm_start(&f, 10, 2, 5000, false, 0) == SCAN_ACT_SWEEP);
    scan_fsm_set_down(&f, true);
    REQUIRE(scan_fsm_entry(&f, 2, 0) == 2);
    REQUIRE(scan_fsm_entry(&f, 2, 1) == 1);
    REQUIRE(scan_fsm_entry(&f, 2, 3) == 9);     /* wraps below 0 */

    scanInput_t in = batch(20, 4, -1);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_SWEEP);
    REQUIRE(f.next == 8);               /* 2 - 4 wraps to 8 */

    /* A hit at entry 6: the scan goes on from 5 afterwards. */
    in = batch(40, 4, 6);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.cur == 6);
    REQUIRE(f.next == 5);

    /* Batch slots are picked the same way down. */
    int16_t dbm[4] = { -130, -130, -60, -130 };
    REQUIRE(scan_fsm_pick(&f, dbm, 4, 1, -100) == 9);

    scan_fsm_set_down(&f, false);
    REQUIRE(scan_fsm_entry(&f, 9, 2) == 1);
}

/*
 * Laurent saw 155.0125 and 160.025 MHz at the MHz changes and asked
 * whether every step is probed. Follow the batches as scan.c builds
 * them (16 entries from f.next, in the sweep direction) and count each
 * entry probed in one lap.
 */
static void sweep_laps(scanFsm_t *f, uint16_t total, int laps,
                       std::vector<int> &seen)
{
    uint32_t probed = 0;

    seen.assign(total, 0);
    while (probed < (uint32_t)total * (uint32_t)laps)
    {
        uint16_t n = (total < SCAN_BATCH) ? total : SCAN_BATCH;

        for (uint16_t i = 0; i < n; i++)
            seen[scan_fsm_entry(f, f->next, i)]++;
        probed += n;
        scanInput_t in = batch(probed, n, -1);
        REQUIRE(scan_fsm_step(f, &in) == SCAN_ACT_SWEEP);
    }
}

TEST_CASE("Scan probes every step of a range, up and down", "[scan]")
{
    /* 144-146 MHz: 161 steps at 12.5 kHz, 81 at 25 kHz; odd starts. */
    const uint16_t totals[] = { 161, 81, 16, 17, 200 };

    for (uint16_t total : totals)
    {
        for (int down = 0; down < 2; down++)
        {
            scanFsm_t f;
            std::vector<int> seen;
            int laps = SCAN_BATCH;  /* a whole number of laps */

            scan_fsm_start(&f, total, 7 % total, 5000, false, 0);
            scan_fsm_set_down(&f, down != 0);
            sweep_laps(&f, total, laps, seen);
            for (uint16_t e = 0; e < total; e++)
                REQUIRE(seen[e] == laps);
        }
    }
}

TEST_CASE("Scan after a hit or a turn misses no step", "[scan]")
{
    scanFsm_t f;
    std::vector<int> seen(40, 0);

    scan_fsm_start(&f, 40, 0, 5000, true, 0);
    /* Batch 0..15 hits entry 5: held, then on from 6. */
    scanInput_t in = batch(10, 16, 5);
    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    REQUIRE(f.next == 6);
    /* Turned round at 6: back down from 5, nothing between skipped. */
    scan_fsm_set_down(&f, true);
    f.next = scan_fsm_entry(&f, f.cur, 1);
    REQUIRE(f.next == 4);
    for (uint16_t i = 0; i < 40; i++)
        seen[scan_fsm_entry(&f, f.next, i)]++;
    for (uint16_t e = 0; e < 40; e++)
        REQUIRE(seen[e] == 1);
}

/* Moves of the bar the way of the sweep, between two screens */
static uint32_t barMove(const scanFsm_t *f, uint16_t from, uint16_t to)
{
    return (uint32_t)(f->down ? from + f->total - to
                              : to + f->total - from) % f->total;
}

TEST_CASE("The progress bar never goes back", "[scan][bar]")
{
    for (bool down : { false, true })
        for (uint16_t total : { 2, 7, 16, 17, 40, 200, 3040, 65534 })
        {
            scanFsm_t f;
            long long now = 0;
            uint16_t shown;
            uint32_t moved = 0;
            unsigned n = 0;

            scan_fsm_start(&f, total, total / 3, 5000, false, now);
            scan_fsm_set_down(&f, down);
            f.confirm_ms = 400;
            shown = scan_fsm_bar(&f, now);

            /* A screen every 25 ms; a batch every 75 ms, with one
             * candidate in three batches that never confirms */
            while (now < 6000)
            {
                scanInput_t in = quiet(now);

                if (f.phase == SCAN_SWEEP && now % 75 == 0)
                {
                    uint16_t len = total < 16 ? total : 16;
                    int hit = (++n % 3 == 0)
                                  ? scan_fsm_entry(&f, f.next, len / 2)
                                  : -1;

                    in = batch(now, len, hit);
                }
                scan_fsm_step(&f, &in);
                now += 25;

                uint16_t bar = scan_fsm_bar(&f, now);
                uint32_t step = barMove(&f, shown, bar);

                CAPTURE(down, total, now, shown, bar);
                REQUIRE(bar < total);
                /* A turn a second at most: 25 ms are 1/40 of the bar. A
                 * step backwards would show as nearly a whole turn. */
                REQUIRE(step <= total / 40u + 1u);
                shown = bar;
                moved += step;
            }
            CAPTURE(down, total);
            REQUIRE(moved > 0);
        }
}

TEST_CASE("The progress bar is on the held channel", "[scan][bar]")
{
    scanFsm_t f;

    scan_fsm_start(&f, 40, 0, 5000, false, 0);
    scanInput_t in = batch(75, 16, 9);

    REQUIRE(scan_fsm_step(&f, &in) == SCAN_ACT_LISTEN);
    in = quiet(100);
    in.active = true;
    scan_fsm_step(&f, &in);
    REQUIRE(f.phase == SCAN_HOLD);
    REQUIRE(scan_fsm_bar(&f, 100) == 9);

    /* Going on: from there, up to the end of the next batch */
    REQUIRE(scan_fsm_next(&f, false) == SCAN_ACT_SWEEP);
    in = batch(200, 16, -1);
    scan_fsm_step(&f, &in);
    REQUIRE(f.next == 26);
    REQUIRE(scan_fsm_bar(&f, 5000) == 26);

    /* Turned round, it starts again from the sweep */
    scan_fsm_set_down(&f, true);
    REQUIRE(scan_fsm_bar(&f, 5000) == 26);
}
