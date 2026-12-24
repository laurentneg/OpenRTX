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
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Values of the Menu > Scan settings (state.settings.scan_*): silence
 * before going on. The VFO scan covers a range of core/scan_ranges.h.
 */
#define SCAN_RESUME_SHORT_MS  2000
#define SCAN_RESUME_LONG_MS   5000
#define SCAN_BATCH            16        /* RSSI probes between decisions */

/* Confirmation windows: how long a candidate may take to show a valid
 * signal (squelch with tone, digital sync, M17 LSF). */
/*
 * Analog: the new channel reaches the RTX thread one UI loop later
 * (25 ms), the BK4819 retunes (5 ms + PLL), the RSSI filter skips the
 * reconfigure step and the FM handler runs every 30 ms; the scan reads
 * the squelch one UI loop after that. 150 ms was often too short, even
 * at S9, and the sweep went round several times before it stopped. A
 * CTCSS/DCS channel also waits for the tone decoder (100-250 ms).
 */
#define SCAN_CONFIRM_ANALOG_MS 400
#define SCAN_CONFIRM_TONE_MS   400   /* added with an RX tone */
#define SCAN_CONFIRM_M17_MS    300
#define SCAN_CONFIRM_DV_MS     600
/* TETRA: burst sync on DMO, and on a TMO cell the time for its voice
 * (traffic seen within a second) to show */
#define SCAN_CONFIRM_TETRA_MS  1500
/* DMR and P25: the receiver settles and locks, then the call must be
 * named (DMR link control, 360 ms in late entry; P25 LDU1) before the
 * filter can take it */
#define SCAN_CONFIRM_DMR_MS    1500
/* P25: the receiver restarts on each candidate, then needs a frame sync
 * and its NID; a voice call's first LDU1 names it 180 ms later */
#define SCAN_CONFIRM_P25_MS    2500

/*
 * Probe threshold of a digital channel (not Auto). The digital modes have
 * no squelch and decode below the FM squelch level: the probe takes the
 * noise floor measured during the sweep plus a margin, kept between
 * SCAN_DV_LOWEST_DBM and the FM threshold. Until the floor is known,
 * min(FM threshold, SCAN_DV_DEFAULT_DBM). The floor is the lower quarter
 * of a batch with SCAN_FLOOR_MIN_SLOTS readings or more, smoothed over
 * the batches.
 */
#define SCAN_DV_FLOOR_MARGIN_DB 6
#define SCAN_DV_LOWEST_DBM      (-122)
#define SCAN_DV_DEFAULT_DBM     (-118)
#define SCAN_FLOOR_MIN_SLOTS    4

/* Dual watch: window given to the other side after each batch. */
#define SCAN_WATCH_ANALOG_MS   150
#define SCAN_WATCH_DV_MS       400

/** What the main screen shows of a running scan. */
typedef struct
{
    scanPhase_t phase;
    bool        mem;        /**< memory channels, else VFO range  */
    uint16_t    pos;        /**< list entry shown                 */
    uint16_t    bar;        /**< entry under the progress cursor  */
    uint16_t    total;      /**< entries in the list              */
    freq_t      freq;       /**< its frequency                    */
    uint8_t     resume_s;   /**< seconds before going on, 0: none */
    bool        dual;       /**< scanning one side of dual watch  */
    bool        side_b;     /**< the scanned side is B            */
    bool        watching;   /**< the other side has the receiver  */
    bool        down;       /**< sweeping toward lower entries    */
    freq_t      lo;         /**< VFO scan: first entry, and the   */
    uint32_t    step;       /**< step of the grid                 */
    uint8_t     plan;       /**< chanPlan scanned by a VFO, or 0  */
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
 * Make the next scan_start of a VFO scan the channels of a channel plan
 * (core/chan_plans.h) instead of a frequency range: one channel after
 * the other in channel order, round from the last to the first. Only
 * when the VFO is on a channel of that plan; used by that start only.
 *
 * @param plan: a chanPlan, CHPLAN_OFF for a frequency range.
 */
void scan_set_plan(uint8_t plan);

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
 * Up / Down during a scan: sweep that way from now on, leaving the
 * channel the scan stopped on; the sweep turns round where it is.
 *
 * @param down: true for lower frequencies (earlier channels).
 * @param sync_rtx: set when the radio must be reconfigured.
 */
void scan_direction(bool down, bool *sync_rtx);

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
 * @return true when the edit focus is on the scanned side (always
 * outside dual watch), false while the user works on the other VFO and
 * the scan goes on in the background.
 */
bool scan_focus_here(void);

/**
 * @return true while state.channel is the scanned side (always outside
 * dual watch), false while the other side has the receiver.
 */
bool scan_on_scan_side(void);

/**
 * VFO scan: go on with the next or previous range (None included) of
 * Menu > Scan > Ranges, from the start of the new list.
 *
 * @param up: true for the next range, false for the one before.
 * @param name: receives the name of the new range ("None").
 * @param len: size of name.
 * @param sync_rtx: set when the radio must be reconfigured.
 * @return false when no VFO scan is running.
 */
bool scan_cycle_range(bool up, char *name, size_t len, bool *sync_rtx);

/**
 * Memory scan: go on with the next or previous bank (all the channels
 * included, empty banks skipped), which becomes the bank of Menu > Banks.
 * The scan restarts after the channel it started from when that one is
 * in the bank, else from the first channel of the bank.
 *
 * @param up: true for the next bank, false for the one before.
 * @param name: receives the name of the bank ("All channels").
 * @param len: size of name.
 * @param sync_rtx: set when the radio must be reconfigured.
 * @return false when no memory scan is running.
 */
bool scan_cycle_bank(bool up, char *name, size_t len, bool *sync_rtx);

#ifdef __cplusplus
}
#endif

#endif /* SCAN_H */
