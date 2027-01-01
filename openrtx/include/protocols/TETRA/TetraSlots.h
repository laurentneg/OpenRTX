/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPENRTX_TETRA_SLOTS_H
#define OPENRTX_TETRA_SLOTS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * The calls on the four timeslots of a TETRA downlink carrier: which one is
 * shown (the one heard) and which others are busy. For the screen only,
 * nothing here decides what is played. No locking: TetraStatus.c does it.
 *
 * Who is on a timeslot is known from the call that holds its usage marker,
 * or from the signalling received on the timeslot itself. Otherwise it stays
 * unknown: never taken from another timeslot.
 */

#define TETRA_SLOTS 4
#define TETRA_SLOTS_OTHERS (TETRA_SLOTS - 1)

/** A timeslot is busy for this long after its last traffic, ms */
#define TETRA_SLOT_BUSY_MS 1500
/** The timeslot shown gives way to another after this long, ms */
#define TETRA_SLOT_HOLD_MS 1000
/** A usage marker stays with its call over a pause this long, ms */
#define TETRA_SLOT_CALL_MS 10000
/** Signalling on a timeslot names the traffic starting within this, ms */
#define TETRA_SLOT_SIG_MS 2000

struct tetraSlotCall {
    uint8_t tn;       /**< Timeslot, 1 to 4 */
    bool group;       /**< dst is a group (GSSI) */
    bool encrypted;   /**< Known to be encrypted */
    uint16_t callId;  /**< Call identifier, 0 if unknown */
    uint32_t dst;     /**< Called (group) SSI, 0 if unknown */
    uint32_t talker;  /**< Talking party SSI, 0 if unknown */
};

struct tetraSlots {
    struct {
        struct tetraSlotCall call;
        uint8_t marker;      /* Usage marker of the last traffic */
        bool traffic, sig;   /* The ticks below are valid */
        long long lastVoice;
        long long lastSig;
    } slot[TETRA_SLOTS];
    uint8_t shown;           /* Timeslot shown, 0 = none yet */
};

/** Forget everything (new frequency). */
void tetraSlots_reset(struct tetraSlots *s);

/**
 * A call was set up or changed hands.
 *
 * @param c: the call; tn is the timeslot whose own signalling it came on, 0
 * if it came on a control channel (then only the timeslots already known to
 * carry this call are updated).
 */
void tetraSlots_call(struct tetraSlots *s, const struct tetraSlotCall *c,
                     long long now);

/** The talker of a call stopped (ended: the call is over). */
void tetraSlots_stop(struct tetraSlots *s, uint16_t callId, bool ended);

/** Encrypted signalling on a timeslot: its call cannot be named. */
void tetraSlots_encrypted(struct tetraSlots *s, uint8_t tn, long long now);

/**
 * A traffic slot was received.
 *
 * @param c: its timeslot and, unless callId is 0, the call it belongs to.
 * @param marker: its usage marker.
 * @param wanted: passes the channel's filter: it can be the one shown.
 * @param heard: timeslot on the speaker, 0 if none: it is the one shown.
 * @return true if this timeslot is the one shown.
 */
bool tetraSlots_traffic(struct tetraSlots *s, const struct tetraSlotCall *c,
                        uint8_t marker, bool wanted, uint8_t heard,
                        long long now);

/** @return true if the timeslot carried traffic lately. */
bool tetraSlots_busy(const struct tetraSlots *s, uint8_t tn, long long now);

/** @return the timeslot shown if it is busy, else 0. */
uint8_t tetraSlots_shown(const struct tetraSlots *s, long long now);

/**
 * The busy timeslots other than the one shown, in order. A call spread over
 * several timeslots is not repeated.
 *
 * @param out: room for TETRA_SLOTS_OTHERS calls.
 * @return number of calls.
 */
unsigned tetraSlots_others(const struct tetraSlots *s, long long now,
                           struct tetraSlotCall *out);

#ifdef __cplusplus
}
#endif

#endif /* OPENRTX_TETRA_SLOTS_H */
