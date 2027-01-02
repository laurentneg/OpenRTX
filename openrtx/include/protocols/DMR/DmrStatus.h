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
/** After a channel change, how long its own timeslot alone may be heard
 * (a voice superframe, for the link control to name its call) */
#define DMR_STATUS_PREF_MS 400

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
     * shown while it lasts and DMR_STATUS_FOCUS_MIN_MS after it, whatever
     * the other timeslot does.
     */
    uint8_t focus;
    long long focusLast;              /**< Tick it was last heard */
    struct dmrStatusCall focusCall;   /**< As it was last heard */
    /*
     * The call a PTT answers: the last one heard of the channel's own
     * (its talkgroup, its RX list, or a private call to this radio, not
     * one taken in by Moni TG alone), for holdMs after it; another
     * timeslot's call does not take its place before that.
     */
    uint32_t holdMs;                  /**< Reply hold, 0 off */
    struct dmrStatusCall replyCall;   /**< start 0: none */
    long long replyLast;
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
 * Another channel: the call heard and the reply hold are dropped, and the
 * channel's own timeslot goes first when both are busy.
 *
 * @param slot: the channel's timeslot, DMR_SLOTS_1 or DMR_SLOTS_2, or
 * DMR_SLOTS_BOTH for none (Auto).
 * @param now: current tick, ms.
 */
void dmrStatus_newChannel(uint8_t slot, long long now);

/**
 * The keypad's # during a call: the other timeslot, if busy, becomes the
 * call heard, played and shown whatever Moni TS and Moni TG (its colour
 * code still), and answered by the PTT, until its reply hold is over.
 *
 * @param now: current tick, ms.
 * @return the timeslot now heard, 1 or 2, or 0 if the other is not busy.
 */
uint8_t dmrStatus_switchSlot(long long now);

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
 * What a PTT answering a call transmits with, for the screen (without
 * copying the whole status on the UI's stack).
 *
 * @param flags: DMR flags, as channel_t nxdn_96.
 * @param tg: talkgroup, or the caller of a private call.
 * @param hz: the frequency received.
 * @return false if no PTT is answering a call.
 */
bool dmrStatus_getAnswer(uint8_t *flags, uint32_t *tg, uint32_t *hz);

/**
 * @return the tick a PTT last found no repeater, 0 never.
 */
long long dmrStatus_noRepeaterTick(void);

/**
 * @return true if a call is one of the channel's: its talkgroup or RX
 * list, or a private call to this radio (not heard by Moni TG alone).
 */
bool dmrStatus_listed(const struct dmrCall *c);

/** A call heard is busy for this long after its last voice or event, ms */
#define DMR_STATUS_BUSY_MS 1500

/**
 * A call on the other timeslot, heard whatever the filter (Moni TS off
 * included): for the screen only, never played nor answered.
 *
 * @param slot: the timeslot of the channel or of the call shown (1, 2).
 * @param now: current tick, ms.
 * @param out: the call, if any.
 * @return true if the other timeslot is busy.
 */
bool dmrStatus_busySlot(uint8_t slot, long long now, struct dmrCall *out);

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
