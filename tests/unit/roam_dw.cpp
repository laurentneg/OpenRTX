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
#include "core/roam_chan.h"
#include "core/scan_banks.h"
#include "core/state.h"
}

/* ---- stubs ------------------------------------------------------------ */

#define NCH 8

/* 0 to 3 plain; 4 a roaming channel; 5, 6 its sites; 7 of another mode */
#define ROAMER 4

static uint8_t t_mode[NCH] = { OPMODE_FM,    OPMODE_FM,    OPMODE_FM,
                               OPMODE_FM,    OPMODE_TETRA, OPMODE_TETRA,
                               OPMODE_TETRA, OPMODE_FM };

static long long t_now = 1000;
static freq_t    t_freq[NCH] = { 430000000, 430100000, 440000000,
                                   440100000, 389000000, 390000000,
                                   391000000, 392000000 };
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
    c->mode = t_mode[pos];
    c->rx_frequency = t_freq[pos];
    c->tx_frequency = t_freq[pos] + 10000000;
    c->power = 1000u + pos;
    if (pos == ROAMER)
    {
        roam_chan_set(c, 2);
        c->tetra.list_index = 3;
    }
    return 0;
}

int mem_bankChannel(uint16_t bank, uint16_t pos)
{
    for (uint16_t ch = 0; ch < NCH; ch++)
        if (scan_bank_has(&state.scan_banks.b[bank], ch) && pos-- == 0)
            return ch;
    return -1;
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
    bool be = state.bank_enabled;
    uint16_t b = state.bank;

    state.bank_enabled = state.dw_bank_enabled;
    state.dw_bank_enabled = be;
    state.bank = state.dw_bank;
    state.dw_bank = b;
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

TEST_CASE("Roaming in dual watch: a bank selected on each VFO",
          "[roam][dual_watch]")
{
    setup(DW_RECV);
    /* The indexes are ranks in the bank of their VFO. */
    state.bank_enabled = true;
    state.bank = 0;
    state.dw_bank_enabled = true;
    state.dw_bank = 1;
    state.dw_channel_index = 0;
    run(60000, true);

    REQUIRE(index_of_side(false) == 1);
    REQUIRE(index_of_side(true) == 1);
    REQUIRE(state.channel.rx_frequency ==
            t_freq[state.dw_side_b ? 3 : 1]);
    REQUIRE(state.dw_channel.rx_frequency ==
            t_freq[state.dw_side_b ? 1 : 3]);
    REQUIRE(state.bank == (state.dw_side_b ? 1 : 0));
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

/* Bank 2, Roaming off: the sites 5 and 6, an FM channel, itself. */
static void setup_chan(uint8_t dw)
{
    scanBank_t *b = &state.scan_banks.b[2];

    setup(dw);
    b->used = 1;
    scan_bank_set(b, ROAMER, true);
    scan_bank_set(b, 5, true);
    scan_bank_set(b, 6, true);
    scan_bank_set(b, 7, true);
    t_dbm[4] = -100;
    t_dbm[5] = -100;
    t_dbm[6] = -70;
    t_dbm[7] = -40;
    load(&state.channel, ROAMER);
    state.channel_index = ROAMER;
}

TEST_CASE("Roaming channel: takes the frequency, keeps the rest",
          "[roam][roam_chan]")
{
    setup_chan(DW_OFF);
    run(2000, false);

    /* On the strongest site at once; the FM channel is not a site. */
    REQUIRE(roam_is_on());
    REQUIRE(state.channel.rx_frequency == t_freq[6]);
    REQUIRE(state.channel.tx_frequency == t_freq[6] + 10000000);
    REQUIRE(state.channel_index == ROAMER);
    REQUIRE(state.channel.power == 1000u + ROAMER);
    REQUIRE(state.channel.tetra.list_index == 3);
    REQUIRE(roam_chan_slot(&state.channel) == 2);

    /* The other site is the strong one later: moves, bank's own off. */
    t_dbm[5] = -60;
    t_dbm[6] = -105;
    run(40000, false);
    REQUIRE(state.channel.rx_frequency == t_freq[5]);
    t_dbm[5] = -105;
    t_dbm[6] = -60;
    run(40000, false);
    REQUIRE(state.channel.rx_frequency == t_freq[6]);

    /* Loaded again from the memory: back on its site, without a probe. */
    uint32_t p = probes;
    load(&state.channel, ROAMER);
    REQUIRE(state.channel.rx_frequency != t_freq[6]);
    run(100, false);
    REQUIRE(state.channel.rx_frequency == t_freq[6]);
    REQUIRE(probes == p);
}

TEST_CASE("Roaming channel: no bank, or a VFO", "[roam][roam_chan]")
{
    setup_chan(DW_OFF);
    state.scan_banks.b[2].used = 0;
    run(40000, false);
    REQUIRE_FALSE(roam_is_on());
    REQUIRE(state.channel.rx_frequency == t_freq[ROAMER]);

    setup_chan(DW_OFF);
    state.channel_is_mem = false;
    run(40000, false);
    REQUIRE_FALSE(roam_is_on());
    REQUIRE(state.channel.rx_frequency == t_freq[ROAMER]);
}

TEST_CASE("Roaming channel in dual watch, with a roaming bank on B",
          "[roam][roam_chan][dual_watch]")
{
    setup_chan(DW_RECV);
    run(60000, true);
    if (state.dw_side_b)
        swap_sides();
    REQUIRE(state.channel_index == ROAMER);
    REQUIRE(state.channel.rx_frequency == t_freq[6]);
    REQUIRE(state.dw_channel_index == 3);
}

TEST_CASE("A roaming bank leaves the roaming channels out",
          "[roam][roam_chan]")
{
    setup_chan(DW_OFF);
    scan_bank_set_roam(&state.scan_banks.b[2], 1);
    scan_bank_set(&state.scan_banks.b[2], 7, false);
    load(&state.channel, 5);
    state.channel_index = 5;
    t_dbm[4] = t_dbm[5] = -100;
    t_dbm[6] = -90;
    run(60000, false);
    REQUIRE(state.channel_index == 6);
}

TEST_CASE("Roaming channel: first site, and the marker", "[roam_chan]")
{
    channel_t c;

    setup_chan(DW_OFF);
    load(&c, ROAMER);
    c.rx_frequency = 0;
    REQUIRE(roam_first_site(&c));
    REQUIRE(c.rx_frequency == t_freq[5]);
    roam_chan_set(&c, 0);               /* a bank of FM channels */
    REQUIRE_FALSE(roam_first_site(&c));

    /* Only the marker makes one, and only in the modes that roam. */
    c.groupList_index = 1;
    REQUIRE_FALSE(roam_chan_is(&c));
    roam_chan_set(&c, 31);
    REQUIRE(roam_chan_slot(&c) == 31);
    c.mode = OPMODE_FM;
    REQUIRE_FALSE(roam_chan_is(&c));
    c.mode = OPMODE_TETRA;
    roam_chan_set(&c, SCAN_BANK_MAX);
    REQUIRE_FALSE(roam_chan_is(&c));
}
