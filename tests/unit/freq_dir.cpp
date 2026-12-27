/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include "core/freq_dir.h"

static channel_t repeater(void)
{
    channel_t c;

    memset(&c, 0, sizeof(c));
    c.mode = OPMODE_FM;
    c.rx_frequency = 145600000;
    c.tx_frequency = 145000000;
    c.fm.txToneEn = 1;
    c.fm.txTone = 12;
    c.fm.rxTone = 3;
    return c;
}

TEST_CASE("Reverse swaps the frequencies and the FM tones", "[freq_dir]")
{
    channel_t c = repeater();
    channel_t r = c;

    REQUIRE(freq_dir_set(false, FREQ_DIR_REVERSE, &c, 4));
    freq_dir_apply(false, &r, 4);
    REQUIRE(r.rx_frequency == 145000000);
    REQUIRE(r.tx_frequency == 145600000);
    REQUIRE(r.fm.rxToneEn == 1);
    REQUIRE(r.fm.rxTone == 12);
    REQUIRE(r.fm.txToneEn == 0);
    REQUIRE(r.fm.txTone == 3);
}

TEST_CASE("Mono transmits on the RX frequency", "[freq_dir]")
{
    channel_t c = repeater();
    channel_t r = c;

    /* It replaces a reverse */
    REQUIRE(freq_dir_set(false, FREQ_DIR_REVERSE, &c, FREQ_DIR_VFO));
    REQUIRE(freq_dir_set(false, FREQ_DIR_MONO, &c, FREQ_DIR_VFO));
    freq_dir_apply(false, &r, FREQ_DIR_VFO);
    REQUIRE(r.rx_frequency == 145600000);
    REQUIRE(r.tx_frequency == 145600000);
    REQUIRE(r.fm.txTone == 12);
}

TEST_CASE("A simplex channel has nothing to reverse", "[freq_dir]")
{
    channel_t c = repeater();

    c.tx_frequency = c.rx_frequency;
    REQUIRE_FALSE(freq_dir_set(false, FREQ_DIR_REVERSE, &c, 4));
    REQUIRE(freq_dir_get(false) == FREQ_DIR_NORMAL);
}

TEST_CASE("Another channel or frequency ends it for good", "[freq_dir]")
{
    channel_t c = repeater();
    channel_t other = c;
    channel_t r;

    REQUIRE(freq_dir_set(false, FREQ_DIR_MONO, &c, 4));
    REQUIRE_FALSE(freq_dir_track(false, &c, 4));
    REQUIRE(freq_dir_get(false) == FREQ_DIR_MONO);

    /* A copy of another channel is left alone */
    other.rx_frequency += 12500;
    r = other;
    freq_dir_apply(false, &r, 4);
    REQUIRE(memcmp(&r, &other, sizeof(r)) == 0);

    REQUIRE(freq_dir_track(false, &other, 4));
    REQUIRE_FALSE(freq_dir_track(false, &c, 4));
    REQUIRE(freq_dir_get(false) == FREQ_DIR_NORMAL);

    /* The same frequencies on another memory channel too */
    REQUIRE(freq_dir_set(false, FREQ_DIR_MONO, &c, 4));
    REQUIRE(freq_dir_track(false, &c, 5));
}

TEST_CASE("Each VFO has its own", "[freq_dir]")
{
    channel_t c = repeater();

    freq_dir_set(false, FREQ_DIR_NORMAL, &c, 0);
    REQUIRE(freq_dir_set(true, FREQ_DIR_REVERSE, &c, 0));
    REQUIRE(freq_dir_get(false) == FREQ_DIR_NORMAL);
    REQUIRE(freq_dir_get(true) == FREQ_DIR_REVERSE);
}
