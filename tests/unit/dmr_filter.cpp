/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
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

static bool callAt(const dmrCall &c, dmrCallWhat what, long long t)
{
    dmrEvent ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = DMR_EV_CALL;
    ev.u.call.what = what;
    ev.u.call.call = c;
    return dmrStatus_onEvent(&ev, t);
}

static bool voiceAt(uint8_t slot, long long t)
{
    static const uint8_t bits[264] = { 0 };
    dmrEvent ev;

    memset(&ev, 0, sizeof(ev));
    ev.type = DMR_EV_VOICE;
    ev.u.voice.slot = slot;
    ev.u.voice.colourCode = 1;
    ev.u.voice.bits = bits;
    ev.u.voice.soft = bits;
    return dmrStatus_onEvent(&ev, t);
}

/* A channel on CC1 and TG 208, RX list 2080 and 91 */
static void channel(bool moniCc, bool moniTg)
{
    static const uint32_t tgs[3] = { 208, 2080, 91 };

    dmrStatus_reset(439000000);
    dmrStatus_newChannel(DMR_SLOTS_BOTH, 0);
    dmrStatus_setHold(0);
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

    /* A private call to us, once the TS1 call's hold is over */
    REQUIRE(callAt(call(2, 1, true, false, OWN), DMR_CALL_START, 2500));
    REQUIRE(voiceAt(2, 2500));

    /* Moni TG: voice plays before the LC */
    channel(false, true);
    REQUIRE(callEvent(call(2, 1, false, true, 0), DMR_CALL_START));
    REQUIRE(voice(2, 1));
}

TEST_CASE("DMR filter: one timeslot asked", "[dmr][filter]")
{
    dmrStatus_reset(439000000);
    dmrStatus_setHold(0);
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

/* Who is shown now: the source ID, 0 for nobody */
static uint32_t shownSrc(long long now)
{
    dmrStatus s;

    dmr_getStatus(&s);
    const dmrStatusCall *c = dmr_shownCall(&s, now);
    return (c != NULL) ? c->call.src : 0;
}

/* Two channels of a hotspot, one per timeslot, Moni TS off */
static void slotChannel(uint8_t slots, bool moniTg)
{
    static const uint32_t tgs[2] = { 208, 91 };

    dmrStatus_setFilter(slots, 1 + 1);
    dmrStatus_setTalkgroups(moniTg, tgs, 2, OWN);
    dmrStatus_refilter();
}

TEST_CASE("DMR filter: channel changed to the other timeslot in a call",
          "[dmr][filter]")
{
    bool moniTg = GENERATE(true, false);
    dmrCall a = call(1, 1, true, true, 208);
    dmrCall b = call(2, 1, true, true, 91);
    a.src = 1111111;
    b.src = 2222222;

    /* Both timeslots busy, the TS2 call started last */
    dmrStatus_reset(439000000);
    dmrStatus_setHold(0);
    slotChannel(DMR_SLOTS_1, moniTg);
    REQUIRE(callEvent(a, DMR_CALL_START));
    REQUIRE_FALSE(callEvent(b, DMR_CALL_START));
    REQUIRE(shownSrc(1000) == 1111111);

    /* To TS2, no new event: its talker shown and heard, not TS1's */
    slotChannel(DMR_SLOTS_2, moniTg);
    REQUIRE(shownSrc(1000) == 2222222);
    REQUIRE(voice(2, 1));
    REQUIRE_FALSE(voice(1, 1));

    /* And back */
    slotChannel(DMR_SLOTS_1, moniTg);
    REQUIRE(shownSrc(1000) == 1111111);
    REQUIRE(voice(1, 1));
    REQUIRE_FALSE(voice(2, 1));

    /* The TS2 call ends meanwhile: nobody there */
    REQUIRE_FALSE(callEvent(b, DMR_CALL_END));
    slotChannel(DMR_SLOTS_2, moniTg);
    REQUIRE(shownSrc(1000) == 0);

    /* A call just ended on TS1 is not shown on TS2 either */
    slotChannel(DMR_SLOTS_1, moniTg);
    REQUIRE(callEvent(a, DMR_CALL_END));
    REQUIRE(shownSrc(1000) == 1111111);
    slotChannel(DMR_SLOTS_2, moniTg);
    REQUIRE(shownSrc(1000) == 0);
}

TEST_CASE("DMR filter: a stopped call stays hidden, a retune forgets",
          "[dmr][filter]")
{
    dmrStatus_reset(439000000);
    dmrStatus_setHold(0);
    slotChannel(DMR_SLOTS_1, true);
    REQUIRE(callEvent(call(1, 1, true, true, 208), DMR_CALL_START));
    REQUIRE(dmrStatus_stopCall(1000));
    slotChannel(DMR_SLOTS_2, true);
    slotChannel(DMR_SLOTS_1, true);
    REQUIRE(shownSrc(1000) == 0);

    /* Another frequency: neither the call nor the one just ended */
    REQUIRE(callEvent(call(1, 1, true, true, 208), DMR_CALL_START));
    dmrStatus_reset(438000000);
    slotChannel(DMR_SLOTS_1, true);
    REQUIRE(shownSrc(1000) == 0);
}

/*
 * The call heard through a repeater, both timeslots monitored: it keeps
 * the speaker and the screen while it lasts and a moment after it. A PTT
 * for the reply hold after it answers the last call of the channel's own
 * (its talkgroups, or to this radio), never one heard by Moni TG alone.
 */
static const dmrStatusCall *shownAt(long long t)
{
    static dmrStatus s;

    dmr_getStatus(&s);
    return dmr_shownCall(&s, t);
}

TEST_CASE("DMR filter: the call heard keeps speaker and screen",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrCall a = call(1, 1, true, true, 208);
    dmrCall b = call(2, 1, true, true, 91);
    b.src = 7654321;

    REQUIRE(callAt(a, DMR_CALL_START, 10000));
    REQUIRE(voiceAt(1, 10060));
    /* The other timeslot starts: not played, not shown big */
    REQUIRE(callAt(b, DMR_CALL_START, 11000));
    REQUIRE_FALSE(voiceAt(2, 11030));
    REQUIRE(voiceAt(1, 11060));
    const dmrStatusCall *s = shownAt(11100);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 1);

    /* Shown smaller as the other timeslot's activity */
    dmrStatus st;
    dmr_getStatus(&st);
    const dmrStatusCall *o = dmr_otherCall(&st, 11100);
    REQUIRE(o != NULL);
    REQUIRE(o->call.slot == 2);
    REQUIRE(o->call.dst == 91);

    /* The call heard ends: kept, heard and answered, for the hold */
    callAt(a, DMR_CALL_END, 12000);
    REQUIRE_FALSE(voiceAt(2, 12500));
    REQUIRE_FALSE(voiceAt(2, 16900));
    s = shownAt(16900);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 1);
    dmrCall r;
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 16900, &r));
    REQUIRE(r.slot == 1);
    REQUIRE(r.dst == 208);
    REQUIRE(r.group);

    /* The hold over: the other timeslot is heard and answered */
    REQUIRE(voiceAt(2, 17100));
    s = shownAt(17100);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 2);
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 17200, &r));
    REQUIRE(r.slot == 2);
    REQUIRE(r.dst == 91);
}

TEST_CASE("DMR filter: Moni TG traffic is held, not answered",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrCall x = call(1, 1, true, true, 9999);
    dmrStatus st;
    dmrCall r;

    REQUIRE(callAt(x, DMR_CALL_START, 1000));
    REQUIRE(voiceAt(1, 1060));
    callAt(x, DMR_CALL_END, 2000);
    /* Heard and shown for the hold, the other timeslot after it */
    REQUIRE_FALSE(voiceAt(2, 6900));
    REQUIRE(shownAt(6900) != NULL);
    REQUIRE(shownAt(6900)->call.dst == 9999);
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 6900, &r));
    REQUIRE(voiceAt(2, 7100));

    /* Hold off: 1 s */
    channel(false, true);
    REQUIRE(callAt(x, DMR_CALL_START, 10000));
    REQUIRE(voiceAt(1, 10060));
    callAt(x, DMR_CALL_END, 11000);
    REQUIRE_FALSE(voiceAt(2, 11500));
    REQUIRE(voiceAt(2, 12100));
}

TEST_CASE("DMR filter: Moni TG traffic is never answered",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrCall x = call(1, 1, true, true, 9999);
    dmrStatus st;
    dmrCall r;

    /* Heard through Moni TG: played, not answered */
    REQUIRE(callAt(x, DMR_CALL_START, 1000));
    REQUIRE(voiceAt(1, 1060));
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 1100, &r));
    callAt(x, DMR_CALL_END, 2000);
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 2100, &r));

    /* A call of the RX list on the same timeslot takes its place */
    dmrCall y = call(2, 1, true, true, 91);
    REQUIRE(callAt(y, DMR_CALL_START, 5000));
    callAt(y, DMR_CALL_END, 6000);
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 6100, &r));
    REQUIRE(r.slot == 2);
    REQUIRE(r.dst == 91);
    /* Moni TG traffic on the other timeslot does not move it */
    REQUIRE(callAt(x, DMR_CALL_START, 8000));
    callAt(x, DMR_CALL_END, 9000);
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 9100, &r));
    REQUIRE(r.dst == 91);
}

TEST_CASE("DMR filter: an answer restarts the hold; off keeps the channel",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrCall a = call(2, 1, true, false, OWN);
    dmrStatus st;
    dmrCall r;

    callAt(a, DMR_CALL_START, 1000);
    callAt(a, DMR_CALL_END, 2000);
    /* The PTT answered it at 6 s: 5 s more from the end of the answer */
    dmrStatus_touchFocus(9000);
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 13500, &r));
    REQUIRE_FALSE(r.group);
    REQUIRE(r.src == 1234567);
    REQUIRE_FALSE(dmr_replyTarget(&st, 14500, &r));

    /* Hold off: a PTT keeps to the channel */
    dmrStatus_setHold(0);
    callAt(a, DMR_CALL_START, 20000);
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 20100, &r));

    /* A retune forgets the call heard */
    dmrStatus_setHold(5000);
    callAt(a, DMR_CALL_START, 30000);
    dmrStatus_reset(439100000);
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 30100, &r));
    REQUIRE(st.holdMs == 5000);
}

TEST_CASE("DMR filter: the channel's calls, for the card", "[dmr][filter]")
{
    channel(false, true);
    REQUIRE(dmrStatus_listed(&(const dmrCall &)call(1, 1, true, true, 208)));
    REQUIRE(dmrStatus_listed(&(const dmrCall &)call(2, 1, true, true, 91)));
    REQUIRE_FALSE(
        dmrStatus_listed(&(const dmrCall &)call(1, 1, true, true, 9999)));
    REQUIRE(dmrStatus_listed(&(const dmrCall &)call(2, 1, true, false, OWN)));
    REQUIRE_FALSE(
        dmrStatus_listed(&(const dmrCall &)call(2, 1, false, true, 0)));
}

TEST_CASE("DMR filter: the other timeslot shown with Moni TS off",
          "[dmr][filter]")
{
    channel(false, false);
    dmrStatus_setFilter(DMR_SLOTS_1, 1 + 1);
    dmrCall b = call(2, 1, true, true, 91);
    dmrCall r;

    /* Not played, not shown big, but busy for the screen */
    REQUIRE_FALSE(callAt(b, DMR_CALL_START, 1000));
    REQUIRE_FALSE(voiceAt(2, 1060));
    REQUIRE(dmrStatus_busySlot(1, 1100, &r));
    REQUIRE(r.slot == 2);
    REQUIRE(r.dst == 91);
    /* Its own timeslot is not "the other" */
    REQUIRE_FALSE(dmrStatus_busySlot(2, 1100, &r));
    /* Voice keeps it busy; silence past the limit lets it go */
    voiceAt(2, 2400);
    REQUIRE(dmrStatus_busySlot(1, 3800, &r));
    REQUIRE_FALSE(dmrStatus_busySlot(1, 2400 + DMR_STATUS_BUSY_MS, &r));
    /* Its end: free at once */
    voiceAt(2, 5000);
    callAt(b, DMR_CALL_END, 5100);
    REQUIRE_FALSE(dmrStatus_busySlot(1, 5200, &r));
    /* Another colour code is not the other slot */
    REQUIRE_FALSE(callAt(call(2, 5, true, true, 91), DMR_CALL_START, 6000));
    REQUIRE_FALSE(dmrStatus_busySlot(1, 6100, &r));
}

TEST_CASE("DMR filter: a channel change drops the hold, its timeslot first",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrStatus_newChannel(DMR_SLOTS_1, 0);
    dmrCall a = call(1, 1, true, true, 208);
    dmrCall b = call(2, 1, true, true, 91);
    b.src = 7654321;

    /* Moni TS: the other timeslot heard, the channel's waits */
    REQUIRE(callAt(b, DMR_CALL_START, 10000));
    REQUIRE(voiceAt(2, 10060));
    REQUIRE(callAt(a, DMR_CALL_START, 11000));
    REQUIRE_FALSE(voiceAt(1, 11030));
    REQUIRE(voiceAt(2, 11060));

    /* Another channel and back: nothing held, the channel's heard */
    dmrStatus_newChannel(DMR_SLOTS_2, 12000);
    dmrStatus_newChannel(DMR_SLOTS_1, 13000);
    dmrStatus st;
    dmrCall r;
    dmr_getStatus(&st);
    REQUIRE_FALSE(dmr_replyTarget(&st, 13010, &r));
    /* Its link control not named yet: the other is not taken meanwhile */
    REQUIRE_FALSE(voiceAt(2, 13020));
    REQUIRE(voiceAt(1, 13050));
    REQUIRE_FALSE(voiceAt(2, 13500));
    REQUIRE(voiceAt(1, 13560));
    const dmrStatusCall *s = shownAt(13600);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 1);
    /* Its end: the PTT answers the channel's call, not the other */
    callAt(a, DMR_CALL_END, 14000);
    REQUIRE_FALSE(voiceAt(2, 14500));
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 14500, &r));
    REQUIRE(r.slot == 1);
    REQUIRE(r.dst == 208);
}

TEST_CASE("DMR filter: after a channel change, the other timeslot alone",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrStatus_newChannel(DMR_SLOTS_1, 20000);
    dmrCall b = call(2, 1, true, true, 91);

    REQUIRE(callAt(b, DMR_CALL_START, 20100));
    /* The channel's timeslot given its superframe first */
    REQUIRE_FALSE(voiceAt(2, 20160));
    /* Free: the other is heard, as Moni TS does */
    REQUIRE(voiceAt(2, 20460));
    const dmrStatusCall *s = shownAt(20500);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 2);
    dmrStatus_newChannel(DMR_SLOTS_BOTH, 0);
}

TEST_CASE("DMR filter: # listens to the other timeslot, answered",
          "[dmr][filter][hold]")
{
    channel(false, true);
    dmrStatus_setHold(5000);
    dmrStatus_newChannel(DMR_SLOTS_1, 0);
    dmrCall a = call(1, 1, true, true, 208);
    dmrCall b = call(2, 1, true, true, 4000); /* not in the RX list */

    REQUIRE(callAt(a, DMR_CALL_START, 10000));
    REQUIRE(voiceAt(1, 10060));
    REQUIRE(callAt(b, DMR_CALL_START, 10100));
    REQUIRE_FALSE(voiceAt(2, 10130));

    /* # : the other timeslot heard, answered with its talkgroup */
    REQUIRE(dmrStatus_switchSlot(10200) == 2);
    REQUIRE(voiceAt(2, 10230));
    REQUIRE_FALSE(voiceAt(1, 10260));
    const dmrStatusCall *s = shownAt(10300);
    REQUIRE(s != NULL);
    REQUIRE(s->call.slot == 2);
    dmrStatus st;
    dmrCall r;
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 10300, &r));
    REQUIRE(r.slot == 2);
    REQUIRE(r.dst == 4000);

    /* Again: back to the channel's */
    REQUIRE(dmrStatus_switchSlot(10400) == 1);
    REQUIRE(voiceAt(1, 10460));
    REQUIRE_FALSE(voiceAt(2, 10490));
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 10500, &r));
    REQUIRE(r.slot == 1);

    /* The other timeslot free: # does nothing */
    callAt(b, DMR_CALL_END, 10600);
    REQUIRE(dmrStatus_switchSlot(10700) == 0);
}

TEST_CASE("DMR filter: # with Moni TS off, for that call only",
          "[dmr][filter][hold]")
{
    channel(false, false);
    dmrStatus_setHold(5000);
    dmrStatus_setFilter(DMR_SLOTS_1, 1 + 1);
    dmrStatus_newChannel(DMR_SLOTS_1, 0);
    dmrCall b = call(2, 1, true, true, 4000);

    REQUIRE_FALSE(callAt(b, DMR_CALL_START, 10000));
    REQUIRE_FALSE(voiceAt(2, 10030));
    REQUIRE(dmrStatus_switchSlot(10100) == 2);
    REQUIRE(voiceAt(2, 10130));
    REQUIRE(callAt(b, DMR_CALL_UPDATE, 10500));
    REQUIRE(voiceAt(2, 10530));
    dmrStatus st;
    dmrCall r;
    dmr_getStatus(&st);
    REQUIRE(dmr_replyTarget(&st, 10600, &r));
    REQUIRE(r.slot == 2);
    REQUIRE(r.dst == 4000);

    /* Its end and hold over: the channel's timeslot alone again */
    callAt(b, DMR_CALL_END, 11000);
    REQUIRE_FALSE(callAt(b, DMR_CALL_START, 16100));
    REQUIRE_FALSE(voiceAt(2, 16130));
}
