/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_FSM_H
#define SCAN_FSM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Exclusions: a bitmap for the first SCAN_LIST_MAX entries of a list
 * (all the memory channels), and a few more entries past them, for a
 * VFO scan over a whole band (up to 65535 steps).
 */
#define SCAN_LIST_MAX 1024
#define SCAN_SKIP_FAR 16

/** Phases of a scan. */
typedef enum
{
    SCAN_OFF = 0,   /**< not scanning                                  */
    SCAN_SWEEP,     /**< probing the list by RSSI, receiver hopping    */
    SCAN_CONFIRM,   /**< candidate loaded, waiting for a valid signal  */
    SCAN_HOLD,      /**< stopped on a channel with activity            */
    SCAN_PAUSE      /**< PTT during the sweep: back home, then resume  */
}
scanPhase_t;

/**
 * Shortest turn of the progress bar. A list of 16 channels is swept in
 * less than 0.1 s, a few turns between two screens: the cursor would seem
 * to jump to and fro.
 */
#define SCAN_BAR_TURN_MS 1000

/** What the caller has to do after a step. */
typedef enum
{
    SCAN_ACT_NONE = 0,
    SCAN_ACT_SWEEP,     /**< probe the next batch from fsm->next      */
    SCAN_ACT_LISTEN,    /**< load the candidate fsm->cur and listen   */
    SCAN_ACT_HOME,      /**< back to the channel the scan started on  */
    SCAN_ACT_WATCH,     /**< dual watch: listen to the other side     */
    SCAN_ACT_UNWATCH    /**< dual watch: back to the scanned side and
                             carry on with the phase                  */
}
scanAction_t;

/**
 * Scan state, without any radio access: the decisions only, so they can
 * be tested on the host. Times are in milliseconds.
 */
typedef struct
{
    scanPhase_t phase;
    uint16_t    total;          /**< entries in the list               */
    uint16_t    next;           /**< first entry of the next batch     */
    uint16_t    cur;            /**< candidate or held entry           */
    long long   since;          /**< start of the confirmation         */
    long long   quiet_since;    /**< start of the silence (hold/pause) */
    uint32_t    confirm_ms;     /**< confirmation window               */
    uint32_t    resume_ms;      /**< silence before resuming, 0: never */
    bool        carrier_only;   /**< stop on RSSI, no confirmation     */

    /*
     * Dual watch: the other side is probed with every batch, at the
     * speed of the scan, and gets a window of watch_ms when it is over
     * its threshold, or after watch_hold_ms of silence on a held
     * channel. It keeps the receiver while active and for watch_hold_ms
     * after.
     */
    bool        dual;
    bool        watching;       /**< the radio is on the other side    */
    bool        w_heard;        /**< activity during this window       */
    long long   watch_since;
    long long   w_last;         /**< last activity on the other side   */
    long long   listen_since;   /**< back on the scanned side          */
    uint32_t    watch_ms;
    uint32_t    watch_hold_ms;
    uint8_t     skip[SCAN_LIST_MAX / 8];
    uint16_t    skip_far[SCAN_SKIP_FAR];  /**< excluded, >= SCAN_LIST_MAX */
    uint8_t     n_far;
    bool        down;           /**< sweep towards lower entries       */

    /* Progress bar, see scan_fsm_bar() */
    bool        at_cur;         /**< decided up to cur, not to next    */
    uint32_t    done;           /**< entries decided since the start   */
    uint32_t    bar;            /**< of them, those the bar has shown  */
    long long   bar_since;      /**< time of its last move             */
}
scanFsm_t;

/** Inputs of one step. */
typedef struct
{
    long long now;
    bool      ptt;          /**< PTT pressed                           */
    bool      active;       /**< valid signal on the loaded channel    */
    bool      w_active;     /**< activity on the other side (watching) */
    bool      batch_done;   /**< the batch from fsm->next was probed   */
    uint16_t  batch_len;    /**< its length                            */
    int       hit;          /**< list entry over the threshold, or -1  */
    bool      w_hit;        /**< the other side, probed with the batch,
                                 is over its threshold                 */
}
scanInput_t;

/**
 * Start a scan on a list.
 *
 * @param f: scan state.
 * @param total: entries in the list, 1 to SCAN_LIST_MAX.
 * @param first: entry to probe first.
 * @param resume_ms: silence before resuming after a stop, 0 for never.
 * @param carrier_only: stop on the RSSI alone.
 * @param now: current time.
 * @return SCAN_ACT_SWEEP, or SCAN_ACT_NONE for an empty list.
 */
scanAction_t scan_fsm_start(scanFsm_t *f, uint16_t total, uint16_t first,
                            uint32_t resume_ms, bool carrier_only,
                            long long now);

/**
 * Share the receiver with the other dual-watch side.
 *
 * @param f: scan state, after scan_fsm_start.
 * @param watch_ms: window given to the other side.
 * @param hold_ms: silence before leaving an active side.
 */
void scan_fsm_set_dual(scanFsm_t *f, uint32_t watch_ms, uint32_t hold_ms);

/**
 * Advance the scan.
 *
 * @param f: scan state.
 * @param in: what happened since the last step.
 * @return what the caller has to do.
 */
scanAction_t scan_fsm_step(scanFsm_t *f, const scanInput_t *in);

/**
 * Leave the held channel at once and go on with the sweep.
 *
 * @param f: scan state.
 * @param exclude: also skip that entry until the scan stops (nuisance).
 * @return SCAN_ACT_SWEEP, or SCAN_ACT_NONE when not stopped on a channel.
 */
scanAction_t scan_fsm_next(scanFsm_t *f, bool exclude);

/**
 * List entry k steps from first in the sweep direction, wrapping.
 *
 * @param f: scan state.
 * @param first: entry to count from.
 * @param k: steps.
 * @return the entry.
 */
uint16_t scan_fsm_entry(const scanFsm_t *f, uint16_t first, uint32_t k);

/**
 * Sweep upwards or downwards from now on. Batches start at fsm->next and
 * go the new way.
 *
 * @param f: scan state.
 * @param down: true for lower entries first.
 */
void scan_fsm_set_down(scanFsm_t *f, bool down);

/**
 * Entry under the cursor of the progress bar. It only moves in the
 * direction of the sweep: it follows the entries decided on, not those
 * being probed (the sweep goes back to a candidate found behind), at
 * SCAN_BAR_TURN_MS a turn at most. On a held channel, that channel.
 *
 * @param f: scan state.
 * @param now: current time.
 * @return the entry.
 */
uint16_t scan_fsm_bar(scanFsm_t *f, long long now);

/** @return true when the entry is excluded. */
bool scan_fsm_skipped(const scanFsm_t *f, uint16_t entry);

/**
 * First entry of a probed batch over the threshold. Batch slot i holds
 * list entry (first + i) modulo total.
 *
 * @param f: scan state, for the excluded entries.
 * @param dbm: readings of the batch, in dBm.
 * @param n: length of the batch.
 * @param first: list entry of slot 0.
 * @param threshold: level to exceed, in dBm.
 * @return the list entry, or -1.
 */
int scan_fsm_pick(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                  uint16_t first, int16_t threshold);

/**
 * As scan_fsm_pick, with one threshold per batch slot.
 *
 * @param thr: level each slot must exceed, in dBm.
 */
int scan_fsm_pick_each(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                       uint16_t first, const int16_t *thr);

/**
 * Noise floor of a probed batch: the reading a quarter of the way up the
 * entries not excluded.
 *
 * @param min_n: fewest readings for an estimate.
 * @param floor_dbm: the floor, in dBm, when there is one.
 * @return false when the batch has fewer than min_n readings.
 */
bool scan_fsm_floor(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                    uint16_t first, uint16_t min_n, int16_t *floor_dbm);

/**
 * Probe threshold of a digital channel: floor + margin, kept between
 * lowest and the FM threshold, or min(FM threshold, unknown) without a
 * floor.
 *
 * @param fm: FM squelch threshold, in dBm.
 * @param known: whether floor_dbm is measured.
 * @param floor_dbm: noise floor, in dBm.
 * @param margin: dB above the floor.
 * @param lowest: lowest threshold allowed, in dBm.
 * @param unknown: threshold used without a floor, in dBm.
 * @return the threshold, in dBm.
 */
int16_t scan_fsm_dv_threshold(int16_t fm, bool known, int16_t floor_dbm,
                              int16_t margin, int16_t lowest,
                              int16_t unknown);

#ifdef __cplusplus
}
#endif

#endif /* SCAN_FSM_H */
