/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>

extern "C" {
#include "core/scan_fsm.h"
}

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
