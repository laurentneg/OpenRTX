/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SPECTRUM_H
#define SPECTRUM_H

#include "core/datatypes.h"
#include "core/settings.h"
#include "rtx/rtx.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Maximum number of RSSI bins. The visible count is smaller and odd. */
#define SPECTRUM_BINS_MAX 160

/** Bar scale, in dBm. Matches the S-meter range. */
#define SPECTRUM_FLOOR_DBM (-130)
#define SPECTRUM_CEIL_DBM  (-50)

/**
 * PLL and RSSI settling time after a hop, in milliseconds.
 * Shorter than this, the AT1846S reports full-scale RSSI on every bin.
 */
#define SPECTRUM_SETTLE_MS 5

/**
 * Settling time after a fast retune (radio_tuneRxFast()), in
 * microseconds: the synthesizer alone is rewritten. The UV-K5 spectrum
 * firmwares read the BK4819 RSSI about 3 ms after a hop.
 */
#define SPECTRUM_FAST_SETTLE_US 3000

/**
 * After a fast retune the RSSI is read every SPECTRUM_FAST_WAIT_US until
 * the readings stay within SPECTRUM_FAST_AGREE_DB, at most
 * SPECTRUM_FAST_WAIT_STEPS times (20 ms). From one quiet column to the
 * next, SPECTRUM_FAST_NEAR_DB apart at most and SPECTRUM_FAST_QUIET_DB
 * above the lowest levels, two readings are enough. Anywhere else the
 * level is on its way up or down, by less than 1 dB from one reading to
 * the next: SPECTRUM_FAST_WINDOW more (3 ms) must agree.
 */
#define SPECTRUM_FAST_WAIT_US    500
#define SPECTRUM_FAST_WAIT_STEPS 40
#define SPECTRUM_FAST_AGREE_DB   1
#define SPECTRUM_FAST_NEAR_DB    2
#define SPECTRUM_FAST_QUIET_DB   6
#define SPECTRUM_FAST_WINDOW     6

/**
 * Wait after the receiver was restarted (radio_enableRx()), on a radio
 * with a fast retune. The BK4819 RSSI then climbs from -160 dBm: 12 dB
 * under the noise after 5 ms, 3 dB after 10 ms (C62, console of
 * 20/12/2026).
 */
#define SPECTRUM_RESTART_MS 10

/**
 * Bins measured per spectrum_hop() call at most. The keys stay served:
 * the sweep stops at once on hold, stop or a new centre.
 */
#define SPECTRUM_HOPS_PER_CALL 8

/**
 * Squelch bar. A column at or above the bar stops the sweep: the radio
 * listens to it until it has stayed SPECTRUM_SQL_HYST_DB under the bar
 * for SPECTRUM_SQL_HANG_MS (end of the call), then the sweep goes on.
 * A column not seen again within SPECTRUM_SQL_CONFIRM_MS of being tuned
 * was a false peak: the sweep goes on at once.
 */
#define SPECTRUM_SQL_HYST_DB     3
#define SPECTRUM_SQL_HANG_MS     2000
#define SPECTRUM_SQL_CONFIRM_MS  600
#define SPECTRUM_SQL_DEFAULT_DBM (-100)

/** Waterfall history, in sweeps: enough for the whole screen height. */
#define SPECTRUM_WF_ROWS 112

/** Peak-hold decay applied once per sweep, in dB. */
#define SPECTRUM_PEAK_DECAY_DB 2

/**
 * Frequency of one bin. Index 0 is the lowest frequency. The middle index
 * is the centre. Count must be odd so the centre lands on a bin.
 *
 * @param center: centre frequency, in Hz.
 * @param step: distance between bins, in Hz.
 * @param count: number of bins.
 * @param index: bin index, from 0.
 * @return frequency of that bin, in Hz.
 */
freq_t spectrum_bin_freq(freq_t center, freq_t step, uint8_t count,
                         uint8_t index);

/**
 * True when freq sits inside a VHF or UHF range. Limits are in MHz, the
 * same units as hwInfo_t.
 *
 * @param freq: frequency in Hz.
 * @param vhf: true when the VHF range is usable.
 * @param vhf_min: lower VHF bound, in MHz.
 * @param vhf_max: upper VHF bound, in MHz.
 * @param uhf: true when the UHF range is usable.
 * @param uhf_min: lower UHF bound, in MHz.
 * @param uhf_max: upper UHF bound, in MHz.
 * @return true when the radio can be tuned there.
 */
bool spectrum_freq_in_limits(freq_t freq, bool vhf, uint16_t vhf_min,
                             uint16_t vhf_max, bool uhf, uint16_t uhf_min,
                             uint16_t uhf_max);

/**
 * True when n is one of the column counts the analyser offers (19, 39,
 * 79 or 159) and fits both SPECTRUM_BINS_MAX and the screen width.
 *
 * @param n: number of columns.
 * @return true when n can be used.
 */
bool spectrum_bins_valid(uint8_t n);

/**
 * Column count to use for a stored value: n itself when valid, else the
 * largest valid count not above SPECTRUM_BINS_DEFAULT.
 *
 * @param n: stored number of columns, possibly out of range.
 * @return a valid number of columns.
 */
uint8_t spectrum_bins_sanitize(uint8_t n);

/**
 * Next valid column count after n, wrapping to the smallest.
 *
 * @param n: current number of columns.
 * @param up: true for the next larger count, false for the next smaller.
 * @return the next valid number of columns.
 */
uint8_t spectrum_bins_next(uint8_t n, bool up);

/**
 * Prepare the scanner. Safe to call again: the previous sweep is dropped.
 * Must be called from the UI thread.
 *
 * @param center: centre frequency, in Hz.
 * @param step: bin spacing, in Hz.
 * @param bins: number of columns, sanitised by spectrum_bins_sanitize.
 */
void spectrum_start(freq_t center, freq_t step, uint8_t bins);

/**
 * Change the number of columns. The readings are cleared; the centre and
 * the step are kept.
 *
 * @param bins: number of columns, sanitised by spectrum_bins_sanitize.
 */
void spectrum_set_bins(uint8_t bins);

/**
 * Prepare the scanner on a table of frequencies, one per column, instead
 * of a centre and a step. A zero entry is an empty column. The middle
 * entry is the centre. Must be called from the UI thread.
 *
 * @param freqs: column frequencies, in Hz.
 * @param n: number of columns, 1 to SPECTRUM_BINS_MAX.
 */
void spectrum_start_list(const freq_t *freqs, uint8_t n);

/**
 * Replace the column frequencies of a table scan. A shift of the same
 * table by a few columns keeps the readings that stay on screen.
 *
 * @param freqs: column frequencies, in Hz.
 * @param n: number of columns, 1 to SPECTRUM_BINS_MAX.
 * @param shift: columns the old table moved left (positive) or right,
 * or anything beyond n to clear the readings.
 */
void spectrum_set_list(const freq_t *freqs, uint8_t n, int shift);

/**
 * Probe a table at 12.5 kHz at least. Its channels have their own width,
 * the receiver that of the channel it came from: at 6.25 kHz a wider
 * signal reads low. Cleared by every start: call it after.
 *
 * @param wide: true for a list of memory channels.
 */
void spectrum_set_list_wide(bool wide);

/**
 * Number of complete sweeps since boot: it changes once every column has
 * been measured again.
 *
 * @return the sweep count.
 */
uint32_t spectrum_sweeps(void);

/**
 * @return the number of spectrum_start() and spectrum_start_list() calls
 * since boot: a user of the sweep tells whether it is still its own.
 */
uint32_t spectrum_starts(void);

/** @return true while the columns come from a table (memory scan). */
bool spectrum_is_list(void);

/** Stop hopping. The UI thread then republishes the channel configuration. */
void spectrum_stop(void);

/** @return true while a spectrum screen owns the receiver. */
bool spectrum_is_active(void);

/** @return true when the sweep is paused on the centre frequency. */
bool spectrum_is_hold(void);

/**
 * Pause or resume the sweep. Pausing retunes to the centre so the FM
 * squelch can open. Resuming mutes the speaker again.
 *
 * @param hold: true to listen, false to sweep.
 */
void spectrum_set_hold(bool hold);

/**
 * Move the centre. A shift of a whole number of bins slides the stored
 * readings with it. Any other change clears them.
 *
 * @param center: new centre frequency, in Hz.
 */
void spectrum_set_center(freq_t center);

/** @return current centre frequency, in Hz. */
freq_t spectrum_get_center(void);

/** @return current bin spacing, in Hz. */
freq_t spectrum_get_step(void);

/** Next wider entry of freq_steps[]. Clears the readings. */
void spectrum_step_up(void);

/** Next narrower entry of freq_steps[]. Clears the readings. */
void spectrum_step_down(void);

/** @return number of bins currently in use. */
uint8_t spectrum_bin_count(void);

/**
 * Bin the sweep will measure next. It wraps forever while the scan runs,
 * so the graph can show that the analyser is still moving.
 *
 * @return index in 0 .. spectrum_bin_count()-1, or 0 when idle.
 */
uint8_t spectrum_scan_pos(void);

/**
 * Copy the latest reading and the peak hold, in dBm.
 *
 * @param live: destination for the last sweep, may be NULL.
 * @param peak: destination for the held peaks, may be NULL.
 * @param n: number of bins to copy.
 */
void spectrum_copy(int16_t *live, int16_t *peak, uint8_t n);

/** @return number of waterfall rows stored, up to SPECTRUM_WF_ROWS. */
uint8_t spectrum_wf_rows(void);

/**
 * Copy one waterfall row: the levels of one complete sweep, in dB above
 * SPECTRUM_FLOOR_DBM (0: nothing heard). The rows slide and clear with
 * the bars.
 *
 * @param age: 0 for the latest sweep, 1 for the one before, and so on.
 * @param dst: destination, n bytes.
 * @param n: number of columns to copy.
 * @return false when there is no such row yet.
 */
bool spectrum_wf_row(uint8_t age, uint8_t *dst, uint8_t n);

/**
 * Tune one bin and store its raw RSSI. Called only from the RTX thread.
 * Skips the FM opmode update, which would sleep 30 ms and open the squelch.
 *
 * @param st: RTX status whose rxFrequency is written for the driver.
 */
void spectrum_hop(rtxStatus_t *st);

/**
 * Level on one frequency, measured as the sweep does, for another search
 * that borrows the receiver (core/close_call.h). Nothing is stored. Called
 * only from the RTX thread, while the spectrum is active and not holding.
 *
 * @param st: RTX status, rxFrequency already written.
 * @return the level in dBm.
 */
rssi_t spectrum_probe(rtxStatus_t *st);

/**
 * Tune the centre once when listening. Called only from the RTX thread.
 *
 * @param st: RTX status whose rxFrequency is written for the driver.
 * @return true when the receiver was just tuned: older RSSI is stale.
 */
bool spectrum_park(rtxStatus_t *st);

/**
 * The receiver was restarted by someone else during the sweep: the next
 * column waits for its RSSI. Called only from the RTX thread.
 *
 * @param new_channel: true when a configuration was just taken.
 */
void spectrum_rx_restarted(bool new_channel);

/**
 * Level of the column listened to while holding, so that it shows on the
 * graph as the sweep's do. Ignored unless parked on it.
 *
 * @param rssi: received level, dBm.
 */
void spectrum_hold_sample(rssi_t rssi);

/**
 * Slide a row of levels as the columns do when the centre moves.
 *
 * @param v: levels, one per column.
 * @param n: number of columns.
 * @param bins: columns the centre moved, positive upwards.
 * @param fill: level of the columns coming in.
 */
void spectrum_slide(int16_t *v, uint8_t n, int bins, int16_t fill);

/**
 * Mode heard while listening (HOLD), see spectrum_listen_of(). The
 * sweep itself always runs in FM.
 *
 * @param mode: operating mode of the channel the spectrum came from.
 */
void spectrum_set_listen_mode(uint8_t mode);

/**
 * @return the mode to receive in: the listen mode while holding, FM
 * while sweeping.
 */
uint8_t spectrum_rx_mode(void);

/**
 * Mode a channel is heard in while holding. FM, AM, USB and LSB as
 * they are; TETRA in FM (its receiver follows a network).
 * A digital mode as it is when the receiver has the channel's settings
 * (VFO spectrum), else through the Auto monitor where the radio has it.
 *
 * @param mode: operating mode of the channel.
 * @param any_params: true when the receiver may have another channel's
 * settings (a list of memory channels).
 * @return the mode to listen in.
 */
uint8_t spectrum_listen_of(uint8_t mode, bool any_params);

/**
 * Mode of each column of a table scan, for the squelch bar and HOLD.
 * Cleared by spectrum_start_list(): call it after.
 *
 * @param modes: operating mode of each column's channel.
 * @param n: number of columns.
 */
void spectrum_set_list_modes(const uint8_t *modes, uint8_t n);

/**
 * Set the squelch bar, in dBm, or remove it. Every start and stop
 * removes it, so only the spectrum screen, which sets it after each
 * start, stops on a signal.
 *
 * @param dbm: level, SPECTRUM_FLOOR_DBM to SPECTRUM_CEIL_DBM, 0 for none.
 */
void spectrum_set_sql(int16_t dbm);

/** @return the squelch bar in dBm, 0 when there is none. */
int16_t spectrum_get_sql(void);

/** @return true while the sweep is held by the squelch bar. */
bool spectrum_is_auto_hold(void);

/**
 * @return the column listened to while holding: the one over the bar,
 * else the centre.
 */
uint8_t spectrum_hold_index(void);

/**
 * End of call on a column held by the squelch bar. Called by the RTX
 * thread on every tick while holding.
 *
 * @param rssi: level on the column now, dBm.
 * @param now: time, in milliseconds.
 * @return true when the hold has just ended and the sweep goes on.
 */
bool spectrum_hold_check(rssi_t rssi, long long now);

#ifdef __cplusplus
}
#endif

#endif /* SPECTRUM_H */
