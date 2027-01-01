/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include "protocols/TETRA/TetraSlots.h"

static tetraSlotCall call(uint8_t tn, uint16_t id, uint32_t dst,
                          uint32_t talker)
{
    tetraSlotCall c = {};
    c.tn = tn;
    c.group = true;
    c.callId = id;
    c.dst = dst;
    c.talker = talker;
    return c;
}

TEST_CASE("TETRA: the three other timeslots beside the one heard",
          "[tetra][slots]")
{
    tetraSlots s;
    tetraSlotCall o[TETRA_SLOTS_OTHERS];
    tetraSlots_reset(&s);

    for (uint8_t tn = 1; tn <= 4; tn++) {
        tetraSlotCall c = call(tn, 100 + tn, 1000 + tn, 5000 + tn);
        tetraSlots_traffic(&s, &c, 4 + tn, true, 2, 1000);
    }
    REQUIRE(tetraSlots_shown(&s, 1000) == 2);
    REQUIRE(tetraSlots_others(&s, 1000, o) == 3);
    REQUIRE(o[0].tn == 1);
    REQUIRE(o[1].tn == 3);
    REQUIRE(o[2].tn == 4);
    REQUIRE(o[2].dst == 1004);
    REQUIRE(o[2].talker == 5004);

    /* The talker stops, then the call ends */
    tetraSlots_stop(&s, 103, false);
    REQUIRE(tetraSlots_others(&s, 1000, o) == 3);
    REQUIRE(o[1].talker == 0);
    REQUIRE(o[1].dst == 1003);
    tetraSlots_stop(&s, 103, true);
    REQUIRE(tetraSlots_others(&s, 1000, o) == 2);

    REQUIRE(tetraSlots_others(&s, 1000 + TETRA_SLOT_BUSY_MS, o) == 0);
    REQUIRE(tetraSlots_shown(&s, 1000 + TETRA_SLOT_BUSY_MS) == 0);
}

TEST_CASE("TETRA: a call outside the filter is never the one shown",
          "[tetra][slots]")
{
    tetraSlots s;
    tetraSlotCall o[TETRA_SLOTS_OTHERS];
    tetraSlots_reset(&s);
    tetraSlotCall a = call(3, 1, 10, 11), b = call(4, 2, 20, 21);

    REQUIRE_FALSE(tetraSlots_traffic(&s, &a, 5, false, 0, 0));
    REQUIRE(tetraSlots_shown(&s, 0) == 0);
    REQUIRE(tetraSlots_traffic(&s, &b, 6, true, 0, 20));
    REQUIRE_FALSE(tetraSlots_traffic(&s, &a, 5, false, 0, 60));
    REQUIRE(tetraSlots_shown(&s, 60) == 4);
    REQUIRE(tetraSlots_others(&s, 60, o) == 1);
    REQUIRE(o[0].dst == 10);
}

TEST_CASE("TETRA: the timeslot shown holds, then gives way", "[tetra][slots]")
{
    tetraSlots s;
    tetraSlots_reset(&s);
    tetraSlotCall a = call(2, 1, 10, 11), b = call(3, 2, 20, 21);

    REQUIRE(tetraSlots_traffic(&s, &a, 5, true, 0, 0));
    REQUIRE_FALSE(tetraSlots_traffic(&s, &b, 6, true, 0, 500));
    REQUIRE(tetraSlots_traffic(&s, &b, 6, true, 0, TETRA_SLOT_HOLD_MS));
}

TEST_CASE("TETRA: nobody is named without proof", "[tetra][slots]")
{
    tetraSlots s;
    tetraSlotCall o[TETRA_SLOTS_OTHERS];
    tetraSlots_reset(&s);
    tetraSlotCall heard = call(1, 9, 90, 91), un = {};
    un.tn = 3;
    tetraSlots_traffic(&s, &heard, 4, true, 1, 0);

    /* A set-up on the control channel for a call seen nowhere */
    tetraSlotCall c = call(0, 7, 70, 71);
    tetraSlots_call(&s, &c, 0);
    tetraSlots_traffic(&s, &un, 5, true, 1, 50);
    REQUIRE(tetraSlots_others(&s, 50, o) == 1);
    REQUIRE(o[0].dst == 0);
    REQUIRE(o[0].talker == 0);

    /* Signalling on the timeslot itself names it, and the name holds */
    c.tn = 3;
    tetraSlots_call(&s, &c, 100);
    tetraSlots_traffic(&s, &un, 5, true, 1, 150);
    tetraSlots_traffic(&s, &un, 5, true, 1, 1400);
    REQUIRE(tetraSlots_others(&s, 1400, o) == 1);
    REQUIRE(o[0].dst == 70);
    REQUIRE(o[0].talker == 71);

    /* After a pause the talker may be another one */
    tetraSlots_traffic(&s, &un, 5, true, 1, 5000);
    tetraSlots_others(&s, 5000, o);
    REQUIRE(o[0].dst == 70);
    REQUIRE(o[0].talker == 0);

    /* Another marker is another call */
    tetraSlots_traffic(&s, &un, 6, true, 1, 5060);
    tetraSlots_others(&s, 5060, o);
    REQUIRE(o[0].dst == 0);
}

TEST_CASE("TETRA: encrypted signalling, and a call on two timeslots",
          "[tetra][slots]")
{
    tetraSlots s;
    tetraSlotCall o[TETRA_SLOTS_OTHERS];
    tetraSlots_reset(&s);
    tetraSlotCall a = call(1, 1, 10, 11), b = a, un = {};
    b.tn = 2;
    un.tn = 4;

    tetraSlots_traffic(&s, &a, 4, true, 1, 0);
    tetraSlots_traffic(&s, &b, 4, true, 1, 10);
    REQUIRE(tetraSlots_others(&s, 10, o) == 0);

    tetraSlots_encrypted(&s, 4, 20);
    tetraSlots_traffic(&s, &un, 7, true, 1, 30);
    REQUIRE(tetraSlots_others(&s, 30, o) == 1);
    REQUIRE(o[0].encrypted);
    REQUIRE(o[0].dst == 0);
}
