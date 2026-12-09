/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_H
#define SCAN_H

#include "core/cps.h"
#include "core/scan_fsm.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Defaults, to be moved to the settings (Menu > Scan) later.
 */
#define SCAN_RESUME_MS        5000      /* silence before going on       */
#define SCAN_CARRIER_ONLY     false     /* stop on a valid signal only   */
#define SCAN_VFO_SPAN_HZ      1000000u  /* VFO scan: +-1 MHz around VFO  */
#define SCAN_BATCH            16        /* RSSI probes between decisions */

/* Confirmation windows: how long a candidate may take to show a valid
 * signal (squelch with tone, digital sync, M17 LSF). */
#define SCAN_CONFIRM_ANALOG_MS 150
#define SCAN_CONFIRM_M17_MS    300
#define SCAN_CONFIRM_DV_MS     600

/* Dual watch: window given to the other side after each batch. */
#define SCAN_WATCH_ANALOG_MS   150
#define SCAN_WATCH_DV_MS       400

/** What the main screen shows of a running scan. */
typedef struct
{
    scanPhase_t phase;
    bool        mem;        /**< memory channels, else VFO range  */
    uint16_t    pos;        /**< list entry shown                 */
    uint16_t    total;      /**< entries in the list              */
    freq_t      freq;       /**< its frequency                    */
    uint8_t     resume_s;   /**< seconds before going on, 0: none */
    bool        dual;       /**< scanning one side of dual watch  */
    bool        side_b;     /**< the scanned side is B            */
    bool        watching;   /**< the other side has the receiver  */
    char        name[CPS_STR_SIZE];
}
scanView_t;

/**
 * Start scanning from the current channel: the memory channels of the
 * current bank (or all) when it is a memory, else the VFO range around
 * it. In dual watch the focused side is scanned while the other side is
 * still watched. TETRA is not scanned.
 *
 * @param valid: returns true for a channel the radio may tune.
 * @param sync_rtx: set when the radio must be reconfigured.
 * @return true when the scan runs.
 */
bool scan_start(bool (*valid)(const channel_t *ch), bool *sync_rtx);

/**
 * Stop the scan.
 *
 * @param keep: stay on the channel the scan stopped on, else go back to
 * the channel the scan started from.
 * @param sync_rtx: set when the radio must be reconfigured.
 */
void scan_stop(bool keep, bool *sync_rtx);

/** @return true while a scan runs. */
bool scan_is_on(void);

/**
 * Leave the channel the scan stopped on and go on at once.
 *
 * @param exclude: skip that channel until the scan stops (nuisance).
 */
void scan_next(bool exclude);

/**
 * Run the scan, from the UI thread loop, with the state lock held.
 *
 * @param sync_rtx: set when the radio must be reconfigured.
 */
void scan_task(bool *sync_rtx);

/**
 * What to show.
 *
 * @param view: receives the scan state.
 */
void scan_view(scanView_t *view);

/**
 * The channel the scan started from, which is what gets saved while
 * scanning.
 *
 * @param ch: receives a pointer to it.
 * @param is_mem: receives true for a memory channel.
 * @param index: receives its selection index.
 * @return true while a scan runs.
 */
bool scan_home(const channel_t **ch, bool *is_mem, uint16_t *index);

/**
 * @return true while state.channel is the scanned side (always outside
 * dual watch), false while the other side has the receiver.
 */
bool scan_on_scan_side(void);

#ifdef __cplusplus
}
#endif

#endif /* SCAN_H */
