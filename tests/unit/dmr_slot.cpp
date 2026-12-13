/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <string.h>
#include <vector>

extern "C" {
#include "protocols/DMR/DmrLink.h"
#include "protocols/DMR/DmrTx.h"
}

/*
 * The timeslot a DMR call is put on: the TACT of a base station's CACH
 * (its TC bit, when the Hamming(7,4) parity passes), the direct mode
 * syncs, or none (a single transmitter, a CACH that fails its parity).
 */

namespace {

std::vector<dmrCall> calls;

void onEvent(void *, const dmrEvent *ev)
{
    if (ev->type == DMR_EV_CALL && ev->u.call.what == DMR_CALL_START)
        calls.push_back(ev->u.call.call);
}

/* A CACH whose TACT carries tc, the rest of its bits zero */
void cachOf(uint8_t *cach, uint8_t tc, bool good)
{
    memset(cach, 0, DMR_CACH_BITS);
    uint8_t at = 1, ls1 = 0, ls0 = 0;
    cach[0] = at;
    cach[4] = tc;
    cach[8] = ls1;
    cach[12] = ls0;
    cach[14] = at ^ tc ^ ls1;
    cach[18] = tc ^ ls1 ^ ls0;
    cach[22] = (uint8_t)((at ^ tc ^ ls0) ^ (good ? 0 : 1));
}

struct Feed {
    dmrLink l;
    uint32_t index = 0;
    dmrTxCall call;

    Feed()
    {
        calls.clear();
        dmrLink_init(&l, onEvent, nullptr);
        memset(&call, 0, sizeof(call));
        call.dst = 2080;
        call.src = 2081234;
    }

    /* One burst: a voice LC header on the given slot (0 or 1), or idle */
    void burst(enum dmrSync sync, int slot, bool header, bool cachGood)
    {
        dmrBurst b;
        memset(&b, 0, sizeof(b));
        if (header)
            dmrTx_lcBurst(b.bits, 1, DMR_DT_VOICE_LC_HEADER, &call);
        b.sync = header ? sync : DMR_SYNC_NONE;
        b.voice = false;
        b.cachValid = (sync == DMR_SYNC_BS);
        if (b.cachValid)
            cachOf(b.cach, (uint8_t)slot, cachGood);
        for (unsigned i = 0; i < DMR_BURST_BITS; i++)
            b.soft[i] = 255;
        b.level = 1;
        b.syncScore = header ? 1 : 0;
        b.index = index++;
        dmrLink_burst(&l, &b);
    }
};

} // namespace

TEST_CASE("DMR slot: base station CACH", "[dmr][slot]")
{
    for (int want = 0; want < 2; want++) {
        Feed f;
        /* The other slot idle, a header on ours, three times */
        for (int k = 0; k < 6; k++) {
            int slot = k & 1;
            f.burst(DMR_SYNC_BS, slot, slot == want, true);
        }
        REQUIRE(calls.size() == 1);
        REQUIRE(calls[0].slot == want + 1);
    }
}

TEST_CASE("DMR slot: a CACH failing its parity names no slot",
          "[dmr][slot]")
{
    Feed f;
    for (int k = 0; k < 6; k++)
        f.burst(DMR_SYNC_BS, k & 1, (k & 1) == 1, false);
    REQUIRE(calls.size() == 1);
    REQUIRE(calls[0].slot == 0);
}

TEST_CASE("DMR slot: direct mode syncs and a single transmitter",
          "[dmr][slot]")
{
    {
        Feed f;
        f.burst(DMR_SYNC_TDMA2, 1, true, true);
        REQUIRE(calls.size() == 1);
        REQUIRE(calls[0].slot == 2);
    }
    {
        Feed f;
        f.burst(DMR_SYNC_TDMA1, 0, true, true);
        REQUIRE(calls.size() == 1);
        REQUIRE(calls[0].slot == 1);
    }
    {
        Feed f;
        f.burst(DMR_SYNC_MS, 0, true, true);
        REQUIRE(calls.size() == 1);
        REQUIRE(calls[0].slot == 0);
    }
}
