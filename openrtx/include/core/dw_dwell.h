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
}
dwDwell_t;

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
