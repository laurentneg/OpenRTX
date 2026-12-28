/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DW_DWELL_H
#define DW_DWELL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Dual watch (Recv): when the receiver leaves the side it is on, as fast
 * as the scan. An analog channel is left as soon as its squelch had the
 * time to open. A digital channel with a frame sync waits for the sync,
 * then for the call to be named; the hold time set in the menu is only
 * the longest wait for a sync that does not come, and the time kept
 * after a call.
 */

/* Status of the RX side read during the first ms after a swap is still
 * the side left: not used. */
#define DW_SETTLE_MS 150

typedef struct
{
    long long now;          /**< current tick, ms                        */
    long long arrived;      /**< tick of the swap to this side           */
    long long heard;        /**< last call heard here, 0 if none         */
    long long lock_since;   /**< digital frame sync since, 0 if none     */
    bool      sync_mode;    /**< a mode with a frame sync to wait for    */
    uint32_t  listen_ms;    /**< no sync: time for the squelch or header */
    uint32_t  confirm_ms;   /**< sync: time from lock to the call named  */
    uint32_t  timeout_ms;   /**< setting: no sync, and after a call      */
    bool      quiet;        /**< no signal on the side (RSSI readings)   */
}
dwDwell_t;

/*
 * Signal on a side, from the raw RSSI readings taken since the receiver
 * was set on it. Two readings above the threshold are a signal: a lone
 * one is a spike of noise or interference. A TDMA mobile (DMR, TETRA in
 * direct mode) sends one slot in two or four: the readings are looked
 * at over more than one of its frames.
 */
typedef enum
{
    DW_CARRIER_UNKNOWN = 0, /**< not enough readings yet                 */
    DW_CARRIER_NONE,        /**< nothing but noise                       */
    DW_CARRIER_PRESENT,     /**< a signal: its squelch or sync is waited */
}
dwCarrier_t;

/* Readings needed, at least, before a side is called quiet */
#define DW_CARRIER_MIN_READINGS 3
/* Margin of a digital signal over the side's noise floor, in dB */
#define DW_FLOOR_MARGIN_DB      6
/* Lowest threshold, and the one used before the floor is known, dBm */
#define DW_LOWEST_DBM           (-122)
#define DW_UNKNOWN_DBM          (-118)
/* A floor above this is a signal, not noise */
#define DW_FLOOR_MAX_DBM        (-110)

/**
 * \brief Signal on the side, from its readings.
 *
 * @param dbm: raw RSSI readings, oldest first.
 * @param n: number of readings.
 * @param age_ms: time since the receiver was set on the side.
 * @param threshold: level of a signal, in dBm.
 * @param window_ms: time the readings must cover (a TDMA frame or more);
 *        a lone reading above the threshold doubles it.
 * @return what the readings show.
 */
dwCarrier_t dw_carrier(const int16_t *dbm, uint8_t n, long long age_ms,
                       int16_t threshold, uint32_t window_ms);

/**
 * \brief Noise floor of a side after a visit.
 *
 * The floor falls at once to a lower reading, and rises by 1 dB a visit
 * at most, only after a visit without any signal (no sync, no call), and
 * never above DW_FLOOR_MAX_DBM: a channel always busy (a control
 * channel) does not become its own floor.
 *
 * @param floor_dbm: floor, updated.
 * @param known: whether the floor is known, updated.
 * @param lowest: lowest reading of the visit, in dBm.
 * @param empty: the visit had no signal at all.
 */
void dw_floor_update(int16_t *floor_dbm, bool *known, int16_t lowest,
                     bool empty);

/**
 * \brief Signal threshold of a digital side.
 *
 * @param floor_dbm: side's noise floor.
 * @param known: whether it is known.
 * @return floor + DW_FLOOR_MARGIN_DB, not under DW_LOWEST_DBM; without a
 *         floor DW_UNKNOWN_DBM.
 */
int16_t dw_dv_threshold(int16_t floor_dbm, bool known);

/**
 * \brief Leave the RX side now.
 *
 * @param d: the side's timings.
 * @return true when the receiver goes to the other side.
 */
bool dw_dwell_leave(const dwDwell_t *d);

#ifdef __cplusplus
}
#endif

#endif /* DW_DWELL_H */
