/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Dual watch leaves a side as fast as the scan: an analog side once its
 * squelch had the time to open, a digital side once its frame sync came
 * and no call was named, or at the setting's time without a sync.
 */

#include <catch2/catch_test_macros.hpp>

extern "C" {
#include "core/dw_dwell.h"
}

static dwDwell_t side(bool sync_mode)
{
    dwDwell_t d = {};

    d.now = 10000;
    d.arrived = 10000;
    d.sync_mode = sync_mode;
    d.listen_ms = 400;
    d.confirm_ms = 1500;
    d.timeout_ms = 2000;
    return d;
}

TEST_CASE("Analog side left once its squelch had the time to open",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(false);

    d.now += 100;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    d.now = d.arrived + 399;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    d.now = d.arrived + 400;
    REQUIRE(dw_dwell_leave(&d));
}

TEST_CASE("A call heard holds for the setting's time after it",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(false);

    d.heard = d.arrived + 500;
    d.now = d.heard + 1999;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    d.now = d.heard + 2000;
    REQUIRE(dw_dwell_leave(&d));
}

TEST_CASE("Digital side without a sync waits the setting's time",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(true);

    d.now = d.arrived + 1999;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    d.now = d.arrived + 2000;
    REQUIRE(dw_dwell_leave(&d));
}

TEST_CASE("Digital side synced but no call: left after the mode's time",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(true);

    d.confirm_ms = 600;
    d.lock_since = d.arrived + 200;
    d.now = d.lock_since + 599;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    /* Before the setting's time: the sync answered sooner. */
    d.now = d.lock_since + 600;
    REQUIRE(dw_dwell_leave(&d));
}

TEST_CASE("A sync late in the wait still gets its time to name the call",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(true);

    d.lock_since = d.arrived + 1900;
    d.now = d.arrived + 2500;
    REQUIRE_FALSE(dw_dwell_leave(&d));
    d.now = d.lock_since + 1500;
    REQUIRE(dw_dwell_leave(&d));
}

TEST_CASE("Nothing decided while the receiver settles",
          "[dual_watch][dwell]")
{
    dwDwell_t d = side(false);

    d.listen_ms = 0;
    d.now = d.arrived + DW_SETTLE_MS - 1;
    REQUIRE_FALSE(dw_dwell_leave(&d));
}
