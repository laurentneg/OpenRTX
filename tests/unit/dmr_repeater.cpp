/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

extern "C" {
#include "protocols/DMR/DmrLink.h"
#include "protocols/DMR/DmrTx.h"
}

/*
 * A repeater's downlink, as the receiver gets it from the discriminator at
 * 48 kHz: a continuous carrier, every 30 ms a CACH then a burst with base
 * station syncs, the timeslots one after the other. A call on one slot, the
 * other idle or carrying another call: each call is found on its own slot.
 */

namespace {

const uint64_t BS_VOICE = 0x755FD7DF75F7ull;
const uint64_t BS_DATA = 0xDFF57D75DF5Dull;
const int SPS = 10;
const int TAPS = 8 * SPS + 1;

struct Heard {
    std::vector<dmrCall> calls;
    unsigned voice[3];
};

void onEvent(void *user, const dmrEvent *ev)
{
    Heard *h = (Heard *) user;

    if (ev->type == DMR_EV_CALL && ev->u.call.what != DMR_CALL_END &&
        ev->u.call.call.ids)
        h->calls.push_back(ev->u.call.call);
    if (ev->type == DMR_EV_VOICE && ev->u.voice.slot <= 2)
        h->voice[ev->u.voice.slot]++;
}

void put(uint8_t *bits, uint64_t value, unsigned n)
{
    for (unsigned i = 0; i < n; i++)
        bits[i] = (uint8_t) ((value >> (n - 1 - i)) & 1);
}

/* A CACH whose TACT names timeslot tc (0 or 1), Hamming(7,4) parity */
void cachOf(uint8_t *cach, uint8_t tc)
{
    memset(cach, 0, DMR_CACH_BITS);
    uint8_t at = 1, ls1 = 0, ls0 = 0;
    cach[0] = at;
    cach[4] = tc;
    cach[8] = ls1;
    cach[12] = ls0;
    cach[14] = at ^ tc ^ ls1;
    cach[18] = tc ^ ls1 ^ ls0;
    cach[22] = at ^ tc ^ ls0;
}

/* Base station sync in place of the mobile one DmrTx puts */
void bsSync(uint8_t *bits, bool voice)
{
    put(&bits[108], voice ? BS_VOICE : BS_DATA, 48);
}

float rrc(float t)
{
    const float a = 0.2f, pi = 3.14159265f;
    if (fabsf(t) < 1e-6f)
        return 1.0f - a + 4.0f * a / pi;
    if (fabsf(fabsf(t) - 1.0f / (4.0f * a)) < 1e-6f)
        return a / sqrtf(2.0f) *
               ((1.0f + 2.0f / pi) * sinf(pi / (4.0f * a)) +
                (1.0f - 2.0f / pi) * cosf(pi / (4.0f * a)));
    return (sinf(pi * t * (1.0f - a)) +
            4.0f * a * t * cosf(pi * t * (1.0f + a))) /
           (pi * t * (1.0f - (4.0f * a * t) * (4.0f * a * t)));
}

/* One call on a slot, or nothing (idle) */
struct SlotCall {
    bool on;
    dmrTxCall call;
};

/*
 * The downlink: frames of two slots, the call's voice LC header (3), its
 * voice superframes, and its terminator; an idle slot carries idle bursts.
 */
std::vector<int16_t> downlink(const SlotCall s[2], unsigned superframes,
                              uint8_t cc)
{
    std::vector<int8_t> sym;
    uint8_t speech[216];
    unsigned total = 3 + 6 * superframes + 2;

    dmrTx_silence(speech);
    for (unsigned n = 0; n < total; n++) {
        for (int ts = 0; ts < 2; ts++) {
            uint8_t cach[DMR_CACH_BITS];
            uint8_t bits[DMR_BURST_BITS];
            dmrTxCall idle;

            memset(&idle, 0, sizeof(idle));
            cachOf(cach, (uint8_t) ts);
            if (!s[ts].on) {
                dmrTx_lcBurst(bits, cc, DMR_DT_IDLE, &idle);
                bsSync(bits, false);
            } else if (n < 3) {
                dmrTx_lcBurst(bits, cc, DMR_DT_VOICE_LC_HEADER, &s[ts].call);
                bsSync(bits, false);
            } else if (n >= total - 2) {
                dmrTx_lcBurst(bits, cc, DMR_DT_TERMINATOR_LC, &s[ts].call);
                bsSync(bits, false);
            } else {
                unsigned v = (n - 3) % 6;

                dmrTx_voiceBurst(bits, cc, v, &s[ts].call, speech);
                if (v == 0)
                    bsSync(bits, true);
            }
            for (int k = 0; k < 12; k++)
                sym.push_back((int8_t) ((cach[2 * k + 1] ? 3 : 1) *
                                        (cach[2 * k] ? -1 : 1)));
            for (int k = 0; k < 132; k++)
                sym.push_back((int8_t) ((bits[2 * k + 1] ? 3 : 1) *
                                        (bits[2 * k] ? -1 : 1)));
        }
    }

    /* Impulses every 10 samples through the RRC, then a little noise */
    float h[TAPS], dc = 0;
    for (int i = 0; i < TAPS; i++) {
        h[i] = rrc((float) (i - TAPS / 2) / SPS);
        if (i % SPS == 0)
            dc += h[i];
    }
    float gain = 6000.0f / (3.0f * dc);
    size_t n = sym.size() * SPS;
    std::vector<int16_t> out(n + 4800, 0);
    srand(1);
    for (size_t k = 0; k < n; k++) {
        float y = 0;
        for (int i = 0; i < TAPS; i++) {
            long x = (long) k - i + TAPS / 2;
            if (x < 0 || x % SPS != 0 || (size_t) (x / SPS) >= sym.size())
                continue;
            y += h[i] * sym[x / SPS];
        }
        y = y * gain + (float) (rand() % 601 - 300);
        out[k] = (int16_t) y;
    }
    return out;
}

Heard receive(const std::vector<int16_t> &rf)
{
    static dmrLink l;
    Heard h;

    memset(h.voice, 0, sizeof(h.voice));
    dmrLink_init(&l, onEvent, &h);
    for (size_t i = 0; i < rf.size(); i += 480)
        dmrLink_process(&l, &rf[i],
                        (unsigned) ((rf.size() - i < 480) ? rf.size() - i
                                                          : 480));
    return h;
}

dmrTxCall groupCall(uint32_t tg, uint32_t src)
{
    dmrTxCall c;

    memset(&c, 0, sizeof(c));
    c.group = true;
    c.dst = tg;
    c.src = src;
    return c;
}

bool heard(const Heard &h, uint8_t slot, uint32_t tg, uint32_t src)
{
    for (const dmrCall &c : h.calls)
        if (c.slot == slot && c.dst == tg && c.src == src && c.group)
            return true;
    return false;
}

} // namespace

TEST_CASE("DMR repeater: a call on TS1, TS2 idle", "[dmr][repeater]")
{
    SlotCall s[2] = { { true, groupCall(2080, 2081234) }, { false, {} } };
    Heard h = receive(downlink(s, 10, 1));

    REQUIRE(heard(h, 1, 2080, 2081234));
    for (const dmrCall &c : h.calls)
        REQUIRE(c.slot == 1);
    REQUIRE(h.voice[1] >= 50);
    REQUIRE(h.voice[2] == 0);
}

TEST_CASE("DMR repeater: a call on TS2, TS1 idle", "[dmr][repeater]")
{
    SlotCall s[2] = { { false, {} }, { true, groupCall(208, 2089999) } };
    Heard h = receive(downlink(s, 10, 3));

    REQUIRE(heard(h, 2, 208, 2089999));
    for (const dmrCall &c : h.calls)
        REQUIRE(c.slot == 2);
    REQUIRE(h.voice[2] >= 50);
    REQUIRE(h.voice[1] == 0);
}

TEST_CASE("DMR repeater: one call on each slot", "[dmr][repeater]")
{
    SlotCall s[2] = { { true, groupCall(9, 2081234) },
                      { true, groupCall(2080, 2085555) } };
    Heard h = receive(downlink(s, 10, 1));

    REQUIRE(heard(h, 1, 9, 2081234));
    REQUIRE(heard(h, 2, 2080, 2085555));
    REQUIRE(h.voice[1] >= 50);
    REQUIRE(h.voice[2] >= 50);
}
