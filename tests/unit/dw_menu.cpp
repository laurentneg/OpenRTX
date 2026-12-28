/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Dual watch (Recv) with a call heard on the VFO not focused: opening a
 * menu moved the receiver to the focused VFO at once and cut the call.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>

extern "C" {
#include "core/dual_watch.h"
#include "core/state.h"
#include "rtx/rtx.h"
}

/* ---- stubs ------------------------------------------------------------ */
state_t state;
static long long now_ms;
static bool squelch_open;
static bool menu_open;

extern "C" {
long long getTick() { return now_ms; }
bool platform_getPttStatus() { return false; }
bool rtx_rxSquelchOpen() { return squelch_open; }
bool dual_watch_paused(void) { return menu_open; }
static rtxStatus_t rtx_st;
const rtxStatus_t *rtx_getStatus() { return &rtx_st; }

/* Raw RSSI readings of the side the receiver is on, 0 = none yet */
static rssi_t fresh_dbm;
static uint8_t rtx_fresh_n;
static long long fresh_since;
uint8_t rtx_freshRssi(rssi_t *buf, uint8_t max, long long *since)
{
    uint8_t n = rtx_fresh_n < max ? rtx_fresh_n : max;

    for (uint8_t i = 0; i < n; i++)
        buf[i] = fresh_dbm;
    *since = fresh_since;
    return n;
}
rssi_t sLevelToRssi(const uint8_t slevel) { return -127 + 6 * slevel; }
}

/* A on 145.500 (RX side), B on 433.500 with the focus, both FM. */
static void setup()
{
    memset(&state, 0, sizeof(state));
    state.settings.dual_watch = DW_RECV;
    state.settings.dw_hold = DW_HOLD_1S;
    state.channel.mode = OPMODE_FM;
    state.channel.rx_frequency = 145500000;
    state.dw_channel.mode = OPMODE_FM;
    state.dw_channel.rx_frequency = 433500000;
    state.dw_focus_b = true;
    now_ms = 1000;
    squelch_open = false;
    menu_open = false;
    rtx_fresh_n = 0;
    fresh_since = 0;

    /* Clear the dwell times kept from the test before (net: no swap). */
    bool sync = false;
    dual_watch_swap(&sync);
    dual_watch_swap(&sync);
}

/* Run the UI loop for ms, one dual watch step every 25 ms. */
static void run(long long ms)
{
    bool sync = false;

    for (long long t = 0; t < ms; t += 25)
    {
        now_ms += 25;
        dual_watch_task(&sync);
    }
}

static bool rx_on_a() { return state.channel.rx_frequency == 145500000; }

TEST_CASE("Menu opened during a call on the other VFO keeps the call",
          "[dual_watch]")
{
    setup();
    squelch_open = true;
    run(200);
    REQUIRE(rx_on_a());

    menu_open = true;
    run(3000);
    REQUIRE(rx_on_a());

    /* The call ends: after the hold time the edited VFO is heard. */
    squelch_open = false;
    run(500);
    REQUIRE(rx_on_a());
    run(1000);
    REQUIRE_FALSE(rx_on_a());
    REQUIRE(state.dw_side_b);
}

TEST_CASE("Menu opened with nothing heard goes to the edited VFO",
          "[dual_watch]")
{
    setup();
    menu_open = true;
    run(50);
    REQUIRE_FALSE(rx_on_a());
    REQUIRE(state.dw_side_b);
}

TEST_CASE("Disp mode still follows the focus at once", "[dual_watch]")
{
    setup();
    state.settings.dual_watch = DW_DISP;
    squelch_open = true;
    run(50);
    REQUIRE_FALSE(rx_on_a());
}

TEST_CASE("A silent FM side is left at the scan's pace", "[dual_watch]")
{
    setup();
    state.settings.dw_hold = DW_HOLD_2S;
    run(300);
    REQUIRE(rx_on_a());
    /* 400 ms, not the 2 s of the setting */
    run(200);
    REQUIRE_FALSE(rx_on_a());
}

TEST_CASE("FM signal on a side holds it, then the setting's time after",
          "[dual_watch]")
{
    setup();
    squelch_open = true;
    run(5000);
    REQUIRE(rx_on_a());
    squelch_open = false;
    run(900);
    REQUIRE(rx_on_a());
    run(200);
    REQUIRE_FALSE(rx_on_a());
}

TEST_CASE("A side with nothing but noise is left at once", "[dual_watch]")
{
    setup();
    state.settings.dw_hold = DW_HOLD_2S;
    state.channel.mode = OPMODE_DMR;
    state.dw_channel.mode = OPMODE_DMR;
    /* The receiver set on A 25 ms after the swap, readings every 10 ms */
    fresh_since = now_ms + 25;
    fresh_dbm = -125;
    run(50);
    rtx_fresh_n = 3;
    REQUIRE(rx_on_a());
    /* The readings cover a DMR frame: noise, on to B */
    run(75);
    REQUIRE_FALSE(rx_on_a());
}

TEST_CASE("A side with a signal waits for its sync", "[dual_watch]")
{
    setup();
    state.settings.dw_hold = DW_HOLD_1S;
    state.channel.mode = OPMODE_DMR;
    state.dw_channel.mode = OPMODE_DMR;
    fresh_since = now_ms + 25;
    fresh_dbm = -100;
    rtx_fresh_n = 8;
    run(500);
    REQUIRE(rx_on_a());
    /* No sync came: the setting's time is the limit */
    run(600);
    REQUIRE_FALSE(rx_on_a());
}
