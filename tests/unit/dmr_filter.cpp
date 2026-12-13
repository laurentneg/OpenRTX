/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <string.h>

extern "C" {
#include "protocols/DMR/DmrStatus.h"
}

/*
 * The DMR receive filter: colour code (Moni CC), talkgroups (Moni TG,
 * the channel TG and its RX list, private calls to the radio ID), the
 * timeslot, and the voice that follows only a call shown.
 */

static const uint32_t OWN = 2081234;

static dmrCall call(uint8_t slot, uint8_t cc, bool ids, bool group,
                    uint32_t dst)
{
    dmrCall c;

    memset(&c, 0, sizeof(c));
    c.slot = slot;
    c.colourCode = cc;
    c.ids = ids;
    c.group = group;
    c.dst = dst;
    c.src = 1234567;
    return c;
}

static bool wanted(const dmrCall &c)
{
    return dmrStatus_wanted(&c);
}

static bool callEvent(const dmrCall &c, dmrCallWhat what)
{
    dmrEvent ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = DMR_EV_CALL;
    ev.u.call.what = what;
    ev.u.call.call = c;
    return dmrStatus_onEvent(&ev, 1000);
}

static bool voice(uint8_t slot, uint8_t cc)
{
    static const uint8_t bits[264] = { 0 };
    dmrEvent ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = DMR_EV_VOICE;
    ev.u.voice.slot = slot;
    ev.u.voice.colourCode = cc;
    ev.u.voice.bits = bits;
    ev.u.voice.soft = bits;
    return dmrStatus_onEvent(&ev, 1000);
}

/* A channel on CC1 and TG 208, RX list 2080 and 91 */
static void channel(bool moniCc, bool moniTg)
{
    static const uint32_t tgs[3] = { 208, 2080, 91 };

    dmrStatus_reset(439000000);
    dmrStatus_setFilter(DMR_SLOTS_BOTH, moniCc ? 0 : 1 + 1);
    dmrStatus_setTalkgroups(moniTg, tgs, 3, OWN);
}

TEST_CASE("DMR filter: colour code", "[dmr][filter]")
{
    channel(false, true);
    REQUIRE(wanted(call(2, 1, true, true, 9)));
    REQUIRE_FALSE(
        wanted(call(2, 3, true, true, 9)));
    REQUIRE(voice(2, 1));
    REQUIRE_FALSE(voice(2, 3));
    /* A colour code not known yet, none heard before: silent */
    REQUIRE_FALSE(voice(2, 0xff));

    channel(true, true);
    REQUIRE(wanted(call(2, 3, true, true, 9)));
    REQUIRE(voice(2, 3));
    REQUIRE(voice(2, 0xff));
}

TEST_CASE("DMR filter: talkgroups and private calls", "[dmr][filter]")
{
    channel(false, false);
    /* The channel TG and the RX list */
    REQUIRE(wanted(call(2, 1, true, true, 208)));
    REQUIRE(
        wanted(call(1, 1, true, true, 2080)));
    REQUIRE(wanted(call(2, 1, true, true, 91)));
    /* Another TG */
    REQUIRE_FALSE(
        wanted(call(2, 1, true, true, 3100)));
    /* Private: to the radio ID only */
    REQUIRE(
        wanted(call(2, 1, true, false, OWN)));
    REQUIRE_FALSE(wanted(call(2, 1, true, false, 3001234)));
    /* A call with no LC yet is not known to be ours */
    REQUIRE_FALSE(
        wanted(call(2, 1, false, true, 0)));

    /* Moni TG: every call */
    channel(false, true);
    REQUIRE(
        wanted(call(2, 1, true, true, 3100)));
    REQUIRE(wanted(call(2, 1, true, false, 3001234)));
    REQUIRE(wanted(call(2, 1, false, true, 0)));
    /* Moni TG does not open the colour code */
    REQUIRE_FALSE(
        wanted(call(2, 4, true, true, 3100)));
}

TEST_CASE("DMR filter: voice follows the call shown", "[dmr][filter]")
{
    channel(false, false);

    /* Late entry: voice before the LC is silent */
    REQUIRE_FALSE(callEvent(call(2, 1, false, true, 0), DMR_CALL_START));
    REQUIRE_FALSE(voice(2, 1));
    /* The LC names another TG: still silent */
    REQUIRE_FALSE(callEvent(call(2, 1, true, true, 3100), DMR_CALL_UPDATE));
    REQUIRE_FALSE(voice(2, 1));
    REQUIRE_FALSE(callEvent(call(2, 1, true, true, 3100), DMR_CALL_END));

    /* Late entry on our TG: silent, then heard once the LC names it */
    REQUIRE_FALSE(callEvent(call(1, 1, false, true, 0), DMR_CALL_START));
    REQUIRE_FALSE(voice(1, 1));
    REQUIRE(callEvent(call(1, 1, true, true, 2080), DMR_CALL_UPDATE));
    REQUIRE(voice(1, 1));

    /* Both slots: TS1 is ours, a call on TS2 for another TG stays silent */
    REQUIRE_FALSE(callEvent(call(2, 1, true, true, 3100), DMR_CALL_START));
    REQUIRE_FALSE(voice(2, 1));
    REQUIRE(voice(1, 1));
    REQUIRE(callEvent(call(1, 1, true, true, 2080), DMR_CALL_END));
    REQUIRE_FALSE(voice(1, 1));

    /* A private call to us */
    REQUIRE(callEvent(call(2, 1, true, false, OWN), DMR_CALL_START));
    REQUIRE(voice(2, 1));

    /* Moni TG: voice plays before the LC */
    channel(false, true);
    REQUIRE(callEvent(call(2, 1, false, true, 0), DMR_CALL_START));
    REQUIRE(voice(2, 1));
}

TEST_CASE("DMR filter: one timeslot asked", "[dmr][filter]")
{
    dmrStatus_reset(439000000);
    dmrStatus_setFilter(DMR_SLOTS_2, 0);
    dmrStatus_setTalkgroups(true, NULL, 0, OWN);
    REQUIRE_FALSE(
        wanted(call(1, 1, true, true, 208)));
    REQUIRE(wanted(call(2, 1, true, true, 208)));
    /* A single transmitter has no slot */
    REQUIRE(wanted(call(0, 1, true, true, 208)));
    REQUIRE_FALSE(voice(1, 1));
    REQUIRE(voice(2, 1));
}
