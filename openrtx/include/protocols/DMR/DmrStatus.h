/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef OPENRTX_DMR_STATUS_H
#define OPENRTX_DMR_STATUS_H

#include <stdbool.h>
#include <stdint.h>
#include "protocols/DMR/DmrLink.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * What the DMR receive mode hears, for the UI: the signal, each timeslot's
 * call, and the recent calls. Written by the rtx thread, read with
 * dmr_getStatus(). The settings' timeslot and colour code filters apply
 * here: a call they exclude is not shown.
 */

/** Recent calls kept */
#define DMR_STATUS_RECENT 8
/** A call is shown this long after it ended, ms */
#define DMR_STATUS_HANG_MS 3000
/** The timeslot heard is kept this long at least after its call, ms */
#define DMR_STATUS_FOCUS_MIN_MS 1000
/** Reply hold by default (Settings > Digital > DMR > Reply hold), ms */
#define DMR_STATUS_HOLD_DEFAULT_MS 5000

/** Timeslot filter */
enum dmrSlotFilter {
    DMR_SLOTS_BOTH = 0,
    DMR_SLOTS_1 = 1,
    DMR_SLOTS_2 = 2,
};

struct dmrStatusCall {
    struct dmrCall call;
    long long start; /**< Tick the call started */
    long long last;  /**< Tick it was last heard, or ended */
    bool active;     /**< Still on */
};

struct dmrStatus {
    bool locked;          /**< Locked to a DMR signal */
    enum dmrSync sync;    /**< What sent it: base station, mobile... */
    bool ccKnown;
    uint8_t colourCode;   /**< Of the last burst decoded */
    long long lastData;   /**< Tick of the last data or idle burst */
    uint8_t lastDataType; /**< Its data type */
    uint8_t lastDataSlot;
    /** Each timeslot's call (index 1 and 2; 0 for a single transmitter) */
    struct dmrStatusCall slot[3];
    struct dmrStatusCall recent[DMR_STATUS_RECENT]; /**< Newest first */
    uint8_t nRecent;
    bool recentStopped;   /**< The newest recent call was stopped on the
                               keypad: not shown once more after it */
    uint16_t symbolError; /**< Symbol error, % of the outer level */
    bool inverted;        /**< Discriminator polarity found inverted */
    uint32_t goodBursts;
    uint32_t badBursts;
    uint32_t tunedHz;
    /*
     * The call heard: its timeslot (index + 1, 0 none) is played and
     * shown while it lasts and holdMs after it (DMR_STATUS_FOCUS_MIN_MS
     * at least), whatever the other timeslot does; a PTT in that time
     * answers it (holdMs not 0).
     */
    uint8_t focus;
    long long focusLast;              /**< Tick it was last heard */
    struct dmrStatusCall focusCall;   /**< As it was last heard */
    uint32_t holdMs;                  /**< Reply hold, 0 off */
    long long noRepeater; /**< Tick a PTT found no repeater, 0 never */
    /*
     * A PTT answering the call heard: the DMR flags (channel_t nxdn_96)
     * and talkgroup or caller it transmits with, for the screen
     */
    bool answerOn;
    uint8_t answerFlags;
    uint32_t answerTg;
};

/**
 * Copy the current DMR status.
 *
 * @param out: destination.
 */
void dmr_getStatus(struct dmrStatus *out);

/**
 * @return the call to show: the call heard (status.focus) while it lasts
 * and for the hold after it, else the newest active one of a timeslot let
 * through, else the last one ended within DMR_STATUS_HANG_MS; NULL if none.
 * Points into status.
 */
const struct dmrStatusCall *dmr_shownCall(const struct dmrStatus *status,
                                          long long now);

/**
 * @return a call on another timeslot than the one shown, active: shown
 * smaller, as the other timeslot's activity; NULL if none. Points into
 * status.
 */
const struct dmrStatusCall *dmr_otherCall(const struct dmrStatus *status,
                                          long long now);

/**
 * The call a PTT answers: the call heard, while it lasts and for the reply
 * hold after it.
 *
 * @param status: the status.
 * @param now: current tick, ms.
 * @param out: the call (its timeslot, colour code, and talkgroup or
 * caller when its link control named it).
 * @return false if there is none (no call, the hold over, or off).
 */
bool dmr_replyTarget(const struct dmrStatus *status, long long now,
                     struct dmrCall *out);

/* For the DMR mode */

/**
 * Set the reply hold.
 *
 * @param ms: how long the call heard is kept after it ends, 0 for off
 * (DMR_STATUS_FOCUS_MIN_MS then, and a PTT keeps to the channel).
 */
void dmrStatus_setHold(uint32_t ms);

/**
 * The call heard was answered: its hold starts again from now.
 *
 * @param now: current tick, ms.
 */
void dmrStatus_touchFocus(long long now);

/**
 * A PTT answers the call heard, or no longer: what it transmits with,
 * for the screen.
 *
 * @param on: answering.
 * @param flags: DMR flags, as channel_t nxdn_96.
 * @param tg: talkgroup, or the caller of a private call.
 */
void dmrStatus_setAnswer(bool on, uint8_t flags, uint32_t tg);

/**
 * A PTT woke no repeater: noted for the UI.
 *
 * @param now: current tick, ms.
 */
void dmrStatus_noRepeater(long long now);

/**
 * Clear the status (new frequency, mode change).
 *
 * @param freq: frequency received, Hz.
 */
void dmrStatus_reset(uint32_t freq);

/**
 * Handle a receiver event.
 *
 * @param ev: event.
 * @param now: current tick, ms.
 * @return true if the filters let it through (a call they exclude is
 * false).
 */
bool dmrStatus_onEvent(const struct dmrEvent *ev, long long now);

/**
 * Update the demodulator figures.
 */
void dmrStatus_setDemod(float symbolError, bool inverted, uint32_t good,
                        uint32_t bad);

/**
 * Set the filters (from the settings).
 *
 * @param slots: enum dmrSlotFilter.
 * @param colourCode: 0 for any, else the colour code plus one.
 */
void dmrStatus_setFilter(uint8_t slots, uint8_t colourCode);

/**
 * Set the talkgroup filter (the channel's receive list, as dv_link had
 * it): a group call is taken only to one of the talkgroups, a private
 * call only to this radio.
 *
 * @param any: take every call (Moni TG).
 * @param tgs: the talkgroups, n of them.
 * @param own: this radio's ID.
 */
void dmrStatus_setTalkgroups(bool any, const uint32_t *tgs, uint8_t n,
                             uint32_t own);

/**
 * Apply the filters just set to the calls in progress: a call they now
 * exclude is no longer shown, and one they now let through is, without
 * waiting for its next event.
 *
 * @return the timeslots whose call has just become shown, bit 0 to 2.
 */
uint8_t dmrStatus_refilter(void);

/**
 * @return true if the filters let a call through.
 */
bool dmrStatus_wanted(const struct dmrCall *c);

/**
 * Stop the call shown (red pressed during it): it is neither shown nor
 * played until it ends, and goes to the recent calls. Called by the UI.
 *
 * @param now: current tick, ms.
 * A call that ended but is still shown is hidden.
 *
 * @return false if no call was on or shown.
 */
bool dmrStatus_stopCall(long long now);

#ifdef __cplusplus
}
#endif

#endif /* OPENRTX_DMR_STATUS_H */
