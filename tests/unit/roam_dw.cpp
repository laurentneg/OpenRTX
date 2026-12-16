/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Roaming (core/roam.c) with dual watch: each VFO on a channel of its own
 * roaming bank must move to the strongest channel of its bank, while the
 * receiver alternates between A and B. The radio, the codeplug and the
 * spectrum sweep are stubs here.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>

extern "C" {
#include "core/dual_watch.h"
#include "core/roam.h"
#include "core/scan_banks.h"
#include "core/state.h"
}

/* ---- stubs ------------------------------------------------------------ */

#define NCH 4

static long long t_now = 1000;
static freq_t    t_freq[NCH] = { 430000000, 430100000, 440000000, 440100000 };
static int16_t   t_dbm[NCH];
static bool      sp_active;
static uint32_t  sp_starts;
static uint32_t  sp_sweeps;
static freq_t    sp_list[64];
static uint8_t   sp_n;
static uint32_t  probes;

extern "C" {
state_t state;

long long getTick()
{
    return t_now;
}

bool platform_getPttStatus()
{
    return false;
}

static int16_t dbm_of(freq_t f)
{
    for (int i = 0; i < NCH; i++)
        if (t_freq[i] == f)
            return t_dbm[i];
    return -130;
}

rssi_t rtx_getRssi()
{
    return dbm_of(state.channel.rx_frequency);
}

int cps_readChannel(channel_t *c, uint16_t pos)
{
    if (pos >= NCH)
        return -1;
    std::memset(c, 0, sizeof(*c));
    c->mode = OPMODE_FM;
    c->rx_frequency = t_freq[pos];
    c->tx_frequency = t_freq[pos];
    return 0;
}

int mem_bankChannel(uint16_t bank, uint16_t pos)
{
    (void)bank;
    return (pos < NCH) ? (int)pos : -1;
}

bool freq_rx_allowed(freq_t freq, bool extended)
{
    (void)freq;
    (void)extended;
    return true;
}

bool freq_mode_tx_allowed(uint8_t mode)
{
    (void)mode;
    return true;
}

void spectrum_start_list(const freq_t *freqs, uint8_t n)
{
    std::memcpy(sp_list, freqs, n * sizeof(freq_t));
    sp_n = n;
    sp_active = true;
    sp_starts++;
    probes++;
}

uint32_t spectrum_starts(void)
{
    return sp_starts;
}

uint32_t spectrum_sweeps(void)
{
    return sp_sweeps;
}

void spectrum_stop(void)
{
    sp_active = false;
}

bool spectrum_is_active(void)
{
    return sp_active;
}

void spectrum_copy(int16_t *live, int16_t *peak, uint8_t n)
{
    (void)peak;
    for (uint8_t i = 0; i < n && i < sp_n; i++)
        live[i] = dbm_of(sp_list[i]);
}

bool scan_is_on(void)
{
    return false;
}

bool dual_watch_rx_active(void)
{
    return false;
}

bool dual_watch_paused(void)
{
    return false;
}
}

/* ---- helpers ---------------------------------------------------------- */

static void load(channel_t *c, uint16_t ch)
{
    cps_readChannel(c, ch);
}

/* A/B swap as core/dual_watch.c does it. */
static void swap_sides(void)
{
    channel_t c = state.channel;
    uint16_t i = state.channel_index;
    bool m = state.channel_is_mem;

    state.channel = state.dw_channel;
    state.dw_channel = c;
    state.channel_index = state.dw_channel_index;
    state.dw_channel_index = i;
    state.channel_is_mem = state.dw_is_mem;
    state.dw_is_mem = m;
    state.dw_side_b = !state.dw_side_b;
}

static uint16_t index_of_side(bool b)
{
    return (state.dw_side_b == b) ? state.channel_index
                                  : state.dw_channel_index;
}

/*
 * Two roaming banks (15 s): bank 0 = channels 0, 1, bank 1 = 2, 3. VFO A
 * on 0, VFO B on 2, no bank selected. Channels 1 and 3 are the strong
 * ones.
 */
static void setup(uint8_t dw)
{
    std::memset(&state, 0, sizeof(state));
    /* The tick never goes back, from one test to the next either. */
    t_now += 100000;
    sp_active = false;
    probes = 0;
    for (int i = 0; i < 2; i++)
    {
        scanBank_t *b = &state.scan_banks.b[i];

        b->used = 1;
        scan_bank_set(b, (uint16_t)(2 * i), true);
        scan_bank_set(b, (uint16_t)(2 * i + 1), true);
        scan_bank_set_roam(b, 1);
    }
    t_dbm[0] = -100;
    t_dbm[1] = -60;
    t_dbm[2] = -100;
    t_dbm[3] = -60;
    state.settings.dual_watch = dw;
    load(&state.channel, 0);
    state.channel_index = 0;
    state.channel_is_mem = true;
    load(&state.dw_channel, 2);
    state.dw_channel_index = 2;
    state.dw_is_mem = true;
}

/*
 * Run the UI loop for ms: roam_task every 25 ms, a sweep of the stub
 * spectrum per tick, and in dual watch a swap every second unless the
 * sweep holds the receiver (threads.c leaves dual watch then).
 */
static void run(long long ms, bool alternate)
{
    long long end = t_now + ms;
    long long next_swap = t_now + 1000;

    while (t_now < end)
    {
        bool sync = false;

        if (sp_active)
            sp_sweeps++;
        else if (alternate && t_now >= next_swap)
        {
            swap_sides();
            next_swap = t_now + 1000;
        }
        roam_task(&sync);
        t_now += 25;
    }
}

TEST_CASE("Roaming in dual watch: each VFO roams over its own bank",
          "[roam][dual_watch]")
{
    setup(DW_RECV);
    run(60000, true);

    REQUIRE(probes >= 2);
    REQUIRE(index_of_side(false) == 1);
    REQUIRE(index_of_side(true) == 3);
    REQUIRE(roam_side_is_on(false));
    REQUIRE(roam_side_is_on(true));
}

TEST_CASE("Roaming in dual watch: a stronger channel later is taken",
          "[roam][dual_watch]")
{
    setup(DW_RECV);
    run(60000, true);
    REQUIRE(index_of_side(false) == 1);
    REQUIRE(index_of_side(true) == 3);

    /* Now the first channel of each bank is the strong one. */
    t_dbm[0] = -50;
    t_dbm[1] = -105;
    t_dbm[2] = -50;
    t_dbm[3] = -105;
    run(90000, true);
    REQUIRE(index_of_side(false) == 0);
    REQUIRE(index_of_side(true) == 2);
}

TEST_CASE("Roaming in single watch still roams the channel heard",
          "[roam]")
{
    setup(DW_OFF);
    run(60000, false);

    REQUIRE(state.channel_index == 1);
    /* VFO B, not heard, is left alone. */
    REQUIRE(state.dw_channel_index == 2);
    REQUIRE(roam_is_on());
    REQUIRE_FALSE(roam_side_is_on(true));
}
