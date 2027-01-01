/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <string.h>
#include "protocols/TETRA/TetraSlots.h"

static bool valid(uint8_t tn)
{
    return tn >= 1 && tn <= TETRA_SLOTS;
}

/**
 * Keep the timeslot, forget who is on it.
 */
static void forget(struct tetraSlotCall *c, uint8_t tn)
{
    memset(c, 0, sizeof(*c));
    c->tn = tn;
}

/**
 * Put a call on a timeslot, keeping what is known of the same call.
 */
static void assign(struct tetraSlotCall *to, const struct tetraSlotCall *c,
                   uint8_t tn)
{
    if (to->callId != c->callId)
        forget(to, tn);
    to->tn = tn;
    to->callId = c->callId;
    if (c->dst != 0) {
        to->dst = c->dst;
        to->group = c->group;
    }
    to->talker = c->talker;
    to->encrypted |= c->encrypted;
}

void tetraSlots_reset(struct tetraSlots *s)
{
    memset(s, 0, sizeof(*s));
}

void tetraSlots_call(struct tetraSlots *s, const struct tetraSlotCall *c,
                     long long now)
{
    if (c->callId == 0)
        return;
    for (uint8_t tn = 1; tn <= TETRA_SLOTS; tn++) {
        struct tetraSlotCall *sc = &s->slot[tn - 1].call;
        if (tn == c->tn) {
            assign(sc, c, tn);
            s->slot[tn - 1].sig = true;
            s->slot[tn - 1].lastSig = now;
        } else if (sc->callId == c->callId) {
            assign(sc, c, tn);
        }
    }
}

void tetraSlots_stop(struct tetraSlots *s, uint16_t callId, bool ended)
{
    if (callId == 0)
        return;
    for (uint8_t tn = 1; tn <= TETRA_SLOTS; tn++) {
        struct tetraSlotCall *sc = &s->slot[tn - 1].call;
        if (sc->callId != callId)
            continue;
        sc->talker = 0;
        if (ended) {
            forget(sc, tn);
            s->slot[tn - 1].traffic = s->slot[tn - 1].sig = false;
        }
    }
}

void tetraSlots_encrypted(struct tetraSlots *s, uint8_t tn, long long now)
{
    if (!valid(tn) || s->slot[tn - 1].call.callId != 0)
        return;
    s->slot[tn - 1].call.tn = tn;
    s->slot[tn - 1].call.encrypted = true;
    s->slot[tn - 1].sig = true;
    s->slot[tn - 1].lastSig = now;
}

bool tetraSlots_traffic(struct tetraSlots *s, const struct tetraSlotCall *c,
                        uint8_t marker, bool wanted, uint8_t heard,
                        long long now)
{
    const uint8_t tn = c->tn;
    if (!valid(tn))
        return false;

    if (c->callId != 0) {
        assign(&s->slot[tn - 1].call, c, tn);
    } else {
        /*
         * Call not known to the decoder: what was on this timeslot before
         * holds while the traffic goes on with the same marker, or if the
         * timeslot's own signalling has just said so
         */
        bool same = s->slot[tn - 1].traffic
                 && s->slot[tn - 1].marker == marker
                 && now - s->slot[tn - 1].lastVoice < TETRA_SLOT_CALL_MS;
        bool told = s->slot[tn - 1].sig
                 && now - s->slot[tn - 1].lastSig < TETRA_SLOT_SIG_MS;
        if (!same && !told)
            forget(&s->slot[tn - 1].call, tn);
        else if (!told && !tetraSlots_busy(s, tn, now))
            s->slot[tn - 1].call.talker = 0; /* Maybe another one now */
    }
    s->slot[tn - 1].marker = marker;
    s->slot[tn - 1].traffic = true;
    s->slot[tn - 1].lastVoice = now;

    if (valid(heard)) {
        s->shown = heard;
    } else if (wanted && s->shown != tn) {
        const unsigned i = s->shown - 1u;
        if (s->shown == 0 || !s->slot[i].traffic
            || now - s->slot[i].lastVoice >= TETRA_SLOT_HOLD_MS)
            s->shown = tn;
    }
    return s->shown == tn;
}

bool tetraSlots_busy(const struct tetraSlots *s, uint8_t tn, long long now)
{
    return valid(tn) && s->slot[tn - 1].traffic
        && now - s->slot[tn - 1].lastVoice < TETRA_SLOT_BUSY_MS;
}

uint8_t tetraSlots_shown(const struct tetraSlots *s, long long now)
{
    return tetraSlots_busy(s, s->shown, now) ? s->shown : 0;
}

unsigned tetraSlots_others(const struct tetraSlots *s, long long now,
                           struct tetraSlotCall *out)
{
    unsigned n = 0;
    uint16_t shownId = valid(s->shown) ? s->slot[s->shown - 1].call.callId : 0;

    for (uint8_t tn = 1; tn <= TETRA_SLOTS && n < TETRA_SLOTS_OTHERS; tn++) {
        const struct tetraSlotCall *sc = &s->slot[tn - 1].call;
        bool seen = sc->callId != 0 && sc->callId == shownId;

        if (tn == s->shown || !tetraSlots_busy(s, tn, now))
            continue;
        for (unsigned i = 0; i < n; i++)
            seen |= sc->callId != 0 && out[i].callId == sc->callId;
        if (!seen)
            out[n++] = *sc;
    }
    return n;
}
