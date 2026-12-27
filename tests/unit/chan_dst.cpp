/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * DMR, P25 and dPMR send to channel_t.dpmr_called. A talkgroup set in
 * one of them came back in the others when the VFO changed mode. Each
 * mode now keeps its own (core/chan_dst.h), in the bytes of the channel
 * description, so the stored channel keeps its layout.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstring>

extern "C" {
#include "core/chan_dst.h"
#include "rtx/rtx.h"
}

/* A channel as cps_getDefaultChannel() and older firmwares left it */
static channel_t oldChannel(uint8_t mode, uint32_t called)
{
    channel_t ch;

    memset(&ch, 0, sizeof(ch));
    ch.mode = mode;
    ch.rx_frequency = 430000000;
    ch.tx_frequency = 430000000;
    ch.dpmr_called = called;
    return ch;
}

/* What the menus do: the talkgroup of the mode in use is dpmr_called */
static void setTg(channel_t *ch, uint32_t v)
{
    ch->dpmr_called = v;
}

/*
 * What the C62 storage does with a channel (c62_channel_store/load):
 * the prefix up to nxdn_ran, then the digital tail. The identity, last,
 * lives elsewhere.
 */
static channel_t storeAndLoad(const channel_t &src)
{
    uint8_t prefix[offsetof(channel_t, nxdn_ran)];
    uint8_t tail[offsetof(channel_t, identity) - offsetof(channel_t, nxdn_ran)];
    channel_t dst;

    memcpy(prefix, &src, sizeof(prefix));
    memcpy(tail, &src.nxdn_ran, sizeof(tail));
    memset(&dst, 0, sizeof(dst));
    memcpy(&dst, prefix, sizeof(prefix));
    memcpy(&dst.nxdn_ran, tail, sizeof(tail));
    return dst;
}

TEST_CASE("Mode talkgroups: the stored channel keeps its layout",
          "[chan_dst]")
{
    /* The C62 image and the Studio use 100-byte channel prefixes */
    REQUIRE(offsetof(channel_t, nxdn_ran) == 100);
    REQUIRE(offsetof(channel_t, mode_dst) == offsetof(channel_t, descr));
    REQUIRE(offsetof(channel_t, mode_dst) + sizeof(chModeDst_t) <=
            offsetof(channel_t, ch_location));
    REQUIRE(sizeof(chModeDst_t) == 20);
    REQUIRE(offsetof(chModeDst_t, tetra) == 16);
}

TEST_CASE("Mode talkgroups: changing one mode leaves the others",
          "[chan_dst]")
{
    channel_t ch = oldChannel(OPMODE_DMR, 1);

    setTg(&ch, 2080);                       /* DMR TG 2080 */
    chan_dst_setMode(&ch, OPMODE_P25);
    REQUIRE(ch.dpmr_called == CHAN_DST_DEFAULT);
    setTg(&ch, 10200);                      /* P25 TG 10200 */
    chan_dst_setMode(&ch, OPMODE_DPMR);
    REQUIRE(ch.dpmr_called == CHAN_DST_DEFAULT);
    setTg(&ch, 1234567);                    /* dPMR called 1234567 */

    chan_dst_setMode(&ch, OPMODE_DMR);
    REQUIRE(ch.dpmr_called == 2080);
    chan_dst_setMode(&ch, OPMODE_P25);
    REQUIRE(ch.dpmr_called == 10200);
    chan_dst_setMode(&ch, OPMODE_DPMR);
    REQUIRE(ch.dpmr_called == 1234567);

    /* Changing the P25 one now leaves DMR and dPMR as they were */
    chan_dst_setMode(&ch, OPMODE_P25);
    setTg(&ch, 91);
    REQUIRE(chan_dst_get(&ch, OPMODE_DMR) == 2080);
    REQUIRE(chan_dst_get(&ch, OPMODE_DPMR) == 1234567);
    REQUIRE(chan_dst_get(&ch, OPMODE_P25) == 91);
    chan_dst_setMode(&ch, OPMODE_DMR);
    REQUIRE(ch.dpmr_called == 2080);
    chan_dst_setMode(&ch, OPMODE_P25);
    REQUIRE(ch.dpmr_called == 91);
}

TEST_CASE("Mode talkgroups: modes without one go through unchanged",
          "[chan_dst]")
{
    channel_t ch = oldChannel(OPMODE_DMR, 2080);

    chan_dst_setMode(&ch, OPMODE_FM);
    chan_dst_setMode(&ch, OPMODE_NXDN);
    chan_dst_setMode(&ch, OPMODE_P25);
    setTg(&ch, 777);
    chan_dst_setMode(&ch, OPMODE_DSTAR);
    chan_dst_setMode(&ch, OPMODE_YSF);
    chan_dst_setMode(&ch, OPMODE_DMR);
    REQUIRE(ch.dpmr_called == 2080);
    chan_dst_setMode(&ch, OPMODE_AUTO);
    chan_dst_setMode(&ch, OPMODE_P25);
    REQUIRE(ch.dpmr_called == 777);
}

TEST_CASE("Mode talkgroups: a mode changed without the helper",
          "[chan_dst]")
{
    /* Airband entry and channel plans set AM/FM directly */
    channel_t ch = oldChannel(OPMODE_DMR, 2080);

    chan_dst_prepare(&ch);
    ch.mode = OPMODE_AM;
    chan_dst_prepare(&ch);
    ch.mode = OPMODE_P25;
    chan_dst_follow(&ch);
    REQUIRE(ch.dpmr_called == CHAN_DST_DEFAULT);
    setTg(&ch, 5);
    chan_dst_setMode(&ch, OPMODE_DMR);
    REQUIRE(ch.dpmr_called == 2080);
}

TEST_CASE("Mode talkgroups: a group set on entering another mode",
          "[chan_dst]")
{
    /* A mode without one writes dpmr_called once it is entered */
    channel_t ch = oldChannel(OPMODE_DMR, 2080);

    chan_dst_setMode(&ch, OPMODE_TETRA);
    ch.dpmr_called = 0;
    chan_dst_setMode(&ch, OPMODE_P25);
    REQUIRE(ch.dpmr_called == CHAN_DST_DEFAULT);
    chan_dst_setMode(&ch, OPMODE_DMR);
    REQUIRE(ch.dpmr_called == 2080);
}

TEST_CASE("Mode talkgroups: a channel saved before them", "[chan_dst]")
{
    SECTION("in a mode with a talkgroup: that mode keeps it")
    {
        channel_t ch = oldChannel(OPMODE_DMR, 2080);

        chan_dst_prepare(&ch);
        REQUIRE(ch.mode_dst.magic == CHAN_DST_MAGIC);
        REQUIRE(ch.mode_dst.holder == OPMODE_DMR);
        REQUIRE(ch.dpmr_called == 2080);
        REQUIRE(chan_dst_get(&ch, OPMODE_DMR) == 2080);
        REQUIRE(chan_dst_get(&ch, OPMODE_P25) == CHAN_DST_DEFAULT);
        REQUIRE(chan_dst_get(&ch, OPMODE_DPMR) == CHAN_DST_DEFAULT);
    }

    SECTION("in a mode without: every mode gets the old value")
    {
        channel_t ch = oldChannel(OPMODE_FM, 4321);

        chan_dst_setMode(&ch, OPMODE_P25);
        REQUIRE(ch.dpmr_called == 4321);
        chan_dst_setMode(&ch, OPMODE_DMR);
        REQUIRE(ch.dpmr_called == 4321);
        chan_dst_setMode(&ch, OPMODE_DPMR);
        REQUIRE(ch.dpmr_called == 4321);
    }

    SECTION("a value P25 cannot send becomes its default")
    {
        channel_t ch = oldChannel(OPMODE_FM, 1234567);

        REQUIRE(chan_dst_get(&ch, OPMODE_P25) == CHAN_DST_DEFAULT);
        REQUIRE(chan_dst_get(&ch, OPMODE_DMR) == 1234567);
        chan_dst_setMode(&ch, OPMODE_P25);
        REQUIRE(ch.dpmr_called == CHAN_DST_DEFAULT);
    }

    SECTION("prepare leaves a channel already set up")
    {
        channel_t ch = oldChannel(OPMODE_DMR, 2080);

        chan_dst_setMode(&ch, OPMODE_P25);
        setTg(&ch, 10200);
        chan_dst_prepare(&ch);
        chan_dst_setMode(&ch, OPMODE_DMR);
        REQUIRE(ch.dpmr_called == 2080);
    }

    SECTION("the old record loads as it was saved")
    {
        channel_t ch = oldChannel(OPMODE_P25, 10200);
        channel_t back = storeAndLoad(ch);

        REQUIRE(memcmp(&back, &ch, offsetof(channel_t, identity)) == 0);
        REQUIRE(back.dpmr_called == 10200);
        REQUIRE(chan_dst_get(&back, OPMODE_P25) == 10200);
        chan_dst_setMode(&back, OPMODE_DMR);
        REQUIRE(back.dpmr_called == CHAN_DST_DEFAULT);
    }
}

TEST_CASE("Mode talkgroups: kept across a save and a reload", "[chan_dst]")
{
    channel_t ch = oldChannel(OPMODE_DMR, 2080);

    chan_dst_setMode(&ch, OPMODE_P25);
    setTg(&ch, 10200);
    chan_dst_setMode(&ch, OPMODE_DPMR);
    setTg(&ch, 99);

    channel_t back = storeAndLoad(ch);

    REQUIRE(back.mode_dst.magic == CHAN_DST_MAGIC);
    REQUIRE(back.dpmr_called == 99);
    chan_dst_setMode(&back, OPMODE_DMR);
    REQUIRE(back.dpmr_called == 2080);
    chan_dst_setMode(&back, OPMODE_P25);
    REQUIRE(back.dpmr_called == 10200);
    chan_dst_setMode(&back, OPMODE_DPMR);
    REQUIRE(back.dpmr_called == 99);
}

TEST_CASE("Single TETRA group of a channel", "[chan_dst][tetra]")
{
    channel_t ch;

    std::memset(&ch, 0, sizeof(ch));
    ch.mode = OPMODE_TETRA;
    REQUIRE(chan_dst_tetraGssi(&ch) == 0);
    /* A description, from before the destinations: not a group */
    std::memset(ch.descr, 'A', sizeof(ch.descr));
    REQUIRE(chan_dst_tetraGssi(&ch) == 0);

    chan_dst_setTetraGssi(&ch, 1234567);
    REQUIRE(chan_dst_tetraGssi(&ch) == 1234567);
    /* The other modes keep theirs, and it comes back with TETRA */
    chan_dst_setMode(&ch, OPMODE_DMR);
    ch.dpmr_called = 2080;
    chan_dst_setMode(&ch, OPMODE_TETRA);
    REQUIRE(chan_dst_tetraGssi(&ch) == 1234567);
    REQUIRE(chan_dst_get(&ch, OPMODE_DMR) == 2080);
    chan_dst_setTetraGssi(&ch, 0);
    REQUIRE(chan_dst_tetraGssi(&ch) == 0);
}
