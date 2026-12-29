/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The VFOs saved at power off or by the periodic save: side A and side
 * B, whatever side the receiver is on. Saved by position (state.channel
 * as A), they came back swapped after a reboot or a flash whenever dual
 * watch was on B or VFO 2 was in use.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>

extern "C" {
#include "core/vfo_store.h"
}

static state_t s;

/* A on 145.500 (VFO), B on 433.500 (VFO), receiver on side A. */
static void setup()
{
    memset(&s, 0, sizeof(s));
    s.channel.rx_frequency = 145500000;
    s.dw_channel.rx_frequency = 433500000;
    s.vfo_channel = s.channel;
    s.dw_vfo_channel = s.dw_channel;
}

/* What dual_watch_swap() does. */
static void swap()
{
    channel_t c = s.channel;
    channel_t v = s.vfo_channel;
    uint16_t i = s.channel_index;
    bool m = s.channel_is_mem;
    bool be = s.bank_enabled;
    uint16_t b = s.bank;

    s.bank_enabled = s.dw_bank_enabled;
    s.dw_bank_enabled = be;
    s.bank = s.dw_bank;
    s.dw_bank = b;

    s.channel = s.dw_channel;
    s.dw_channel = c;
    s.vfo_channel = s.dw_vfo_channel;
    s.dw_vfo_channel = v;
    s.channel_index = s.dw_channel_index;
    s.dw_channel_index = i;
    s.channel_is_mem = s.dw_is_mem;
    s.dw_is_mem = m;
    s.dw_side_b = !s.dw_side_b;
}

TEST_CASE("VFO A and B saved in place, receiver on A", "[vfo_store]")
{
    vfoStore_t st;

    setup();
    vfo_store_get(&s, NULL, false, 0, true, &st);
    REQUIRE(st.vfo_a->rx_frequency == 145500000);
    REQUIRE(st.vfo_b->rx_frequency == 433500000);
}

TEST_CASE("VFO A and B not swapped, receiver on B", "[vfo_store]")
{
    vfoStore_t st;

    setup();
    swap();
    REQUIRE(s.channel.rx_frequency == 433500000);
    vfo_store_get(&s, NULL, false, 0, true, &st);
    REQUIRE(st.vfo_a->rx_frequency == 145500000);
    REQUIRE(st.vfo_b->rx_frequency == 433500000);
    REQUIRE_FALSE(st.mem_a);
}

TEST_CASE("Side A on a memory channel, receiver on B", "[vfo_store]")
{
    vfoStore_t st;

    setup();
    s.channel_is_mem = true;
    s.channel_index = 7;
    s.channel.rx_frequency = 446006250;  /* the memory channel */
    swap();
    vfo_store_get(&s, NULL, false, 0, true, &st);
    REQUIRE(st.mem_a);
    REQUIRE(st.index_a == 7);
    REQUIRE(st.vfo_a->rx_frequency == 145500000);  /* A's VFO snapshot */
    REQUIRE(st.vfo_b->rx_frequency == 433500000);
}

TEST_CASE("Side B on a memory channel, either receiver side", "[vfo_store]")
{
    vfoStore_t st;

    setup();
    s.dw_is_mem = true;
    s.dw_channel_index = 12;
    s.dw_channel.rx_frequency = 446093750;  /* the memory channel */
    vfo_store_get(&s, NULL, false, 0, true, &st);
    REQUIRE(st.mem_b);
    REQUIRE(st.index_b == 12);
    REQUIRE_FALSE(st.mem_a);
    REQUIRE(st.vfo_b->rx_frequency == 433500000);  /* B's VFO snapshot */
    swap();
    vfo_store_get(&s, NULL, false, 0, true, &st);
    REQUIRE(st.mem_b);
    REQUIRE(st.index_b == 12);
    REQUIRE_FALSE(st.mem_a);
}

TEST_CASE("Each side keeps its own bank, either receiver side",
          "[vfo_store]")
{
    vfoStore_t st;

    setup();
    s.dw_bank_enabled = true;
    s.dw_bank = 4;
    for (int i = 0; i < 2; i++)
    {
        vfo_store_get(&s, NULL, false, 0, true, &st);
        REQUIRE_FALSE(st.bank_en_a);
        REQUIRE(st.bank_en_b);
        REQUIRE(st.bank_b == 4);
        swap();
    }
}

TEST_CASE("Scan of side A while the receiver is on B", "[vfo_store]")
{
    vfoStore_t st;
    channel_t home;

    setup();
    swap();
    memset(&home, 0, sizeof(home));
    home.rx_frequency = 144800000;
    vfo_store_get(&s, &home, false, 0, false, &st);
    REQUIRE(st.vfo_a->rx_frequency == 144800000);
    REQUIRE(st.vfo_b->rx_frequency == 433500000);
}

TEST_CASE("Scan of side B with the receiver on it", "[vfo_store]")
{
    vfoStore_t st;
    channel_t home;

    setup();
    swap();
    memset(&home, 0, sizeof(home));
    home.rx_frequency = 430000000;
    vfo_store_get(&s, &home, false, 0, true, &st);
    REQUIRE(st.vfo_a->rx_frequency == 145500000);
    REQUIRE(st.vfo_b->rx_frequency == 430000000);
}
