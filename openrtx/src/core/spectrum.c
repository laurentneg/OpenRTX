/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/freq_step.h"
#include "core/spectrum.h"
#include "core/state.h"
#include "core/freq_limits.h"
#include "hwconfig.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include <pthread.h>
#include <string.h>

/*
 * The emulator has no receiver to tune: its sweep draws moving carriers.
 * tests/unit/spectrum_sweep.cpp defines SPECTRUM_TUNES_RADIO to run the
 * radio's sweep against a simulated receiver.
 */
#if !defined(PLATFORM_LINUX) && !defined(SPECTRUM_TUNES_RADIO)
#define SPECTRUM_TUNES_RADIO
#endif

static pthread_mutex_t lock;
static bool lock_ready;

static bool active;
static bool holding;
static bool park_due;
static bool af_muted;
static uint32_t epoch;
static freq_t center_freq;
static freq_t step_hz;
static uint8_t count;
static uint8_t scan_index;
static int16_t live_dbm[SPECTRUM_BINS_MAX];
static int16_t peak_dbm[SPECTRUM_BINS_MAX];
static bool list_mode;
static uint8_t listen_mode = OPMODE_FM;
static uint32_t sweeps;
static uint32_t starts;   /* spectrum_start*() calls, see spectrum_starts() */
static freq_t list_freq[SPECTRUM_BINS_MAX];

/*
 * Squelch bar: a column at or above sql_dbm stops the sweep and the
 * radio listens to it (auto hold) until the signal has been gone
 * SPECTRUM_SQL_HANG_MS, then the sweep goes on. 0: no bar. Set by the
 * spectrum screen only: every start clears it, so the scan and the
 * roaming probes, which also sweep, never stop on their own.
 */
static int16_t sql_dbm;
static bool auto_hold;
static uint8_t listen_index;     /* column listened to while holding */
static bool hold_armed;          /* hold_last valid: the column is tuned */
static bool hold_heard;          /* the signal was seen after tuning */
static long long hold_last;      /* last time the signal was above */
/* A column released by hand stays quiet until it drops under the bar. */
static bool sql_skip[SPECTRUM_BINS_MAX];
/* Table scan: mode to listen in, per column (spectrum_set_list_modes). */
static uint8_t col_mode[SPECTRUM_BINS_MAX];
static bool col_modes;

/*
 * False: the next column is tuned in full (switches, filter, mode), the
 * others only retune. A full tune restarts the RSSI, so the sweep does it
 * only when the receiver was used for something else; the driver asks for
 * one by refusing the fast retune (other LNA, other mode, receiver off).
 */
static bool tuned_valid;

/* Level of the last column measured, and the lowest ones around. */
#define NO_LEVEL 1
static rssi_t last_level = NO_LEVEL;
static rssi_t low_level = NO_LEVEL;
static uint8_t low_age;

/* Memory channels probed at 12.5 kHz from a 6.25 kHz channel. */
static bool list_wide;
static bool width_kept;

/*
 * Waterfall: one row per complete sweep, newest at wf_head. A cell is the
 * level above SPECTRUM_FLOOR_DBM in dB, 0 for nothing heard. 18 KB, so
 * in PSRAM where the platform has it.
 */
#if defined(PLATFORM_C62)
#define WF_RAM __attribute__((section(".psram_section")))
#else
#define WF_RAM
#endif

static uint8_t wf[SPECTRUM_WF_ROWS][SPECTRUM_BINS_MAX] WF_RAM;
static uint8_t wf_head;
static uint8_t wf_rows;

static void ensure_lock(void)
{
    if (lock_ready)
        return;
    pthread_mutex_init(&lock, NULL);
    lock_ready = true;
}

static const uint8_t bins_choices[] = { 19, 39, 79, 159 };
#define BINS_CHOICES (sizeof(bins_choices) / sizeof(bins_choices[0]))

bool spectrum_bins_valid(uint8_t n)
{
    if (n >= SPECTRUM_BINS_MAX || n > CONFIG_SCREEN_WIDTH)
        return false;
    for (size_t i = 0; i < BINS_CHOICES; i++)
    {
        if (bins_choices[i] == n)
            return true;
    }
    return false;
}

uint8_t spectrum_bins_sanitize(uint8_t n)
{
    uint8_t best = bins_choices[0];

    if (spectrum_bins_valid(n))
        return n;
    for (size_t i = 0; i < BINS_CHOICES; i++)
    {
        uint8_t c = bins_choices[i];

        if (c <= SPECTRUM_BINS_DEFAULT && spectrum_bins_valid(c))
            best = c;
    }
    return best;
}

uint8_t spectrum_bins_next(uint8_t n, bool up)
{
    size_t i;
    size_t valid = 0;

    /* The choices are sorted and the valid ones are a prefix. */
    for (i = 0; i < BINS_CHOICES; i++)
    {
        if (spectrum_bins_valid(bins_choices[i]))
            valid = i + 1;
    }
    if (valid == 0)
        return bins_choices[0];

    n = spectrum_bins_sanitize(n);
    for (i = 0; i < valid; i++)
    {
        if (bins_choices[i] == n)
            break;
    }
    if (i >= valid)
        i = 0;
    if (up)
        i = (i + 1) % valid;
    else
        i = (i + valid - 1) % valid;
    return bins_choices[i];
}

static void clear_bins(void)
{
    for (uint8_t i = 0; i < SPECTRUM_BINS_MAX; i++)
    {
        live_dbm[i] = SPECTRUM_FLOOR_DBM;
        peak_dbm[i] = SPECTRUM_FLOOR_DBM;
    }
    scan_index = 0;
    wf_rows = 0;
    memset(sql_skip, 0, sizeof(sql_skip));
    epoch++;
}

/*
 * The columns moved under an auto hold: the column heard is no longer
 * where it was, so the sweep goes on. A hold by hand stays on the centre.
 */
static void end_auto_hold(void)
{
    if (!auto_hold)
        return;
    auto_hold = false;
    holding = false;
    park_due = false;
    af_muted = false;
    tuned_valid = false;
}

/* Store the sweep just finished as the newest waterfall row. */
static void wf_push(void)
{
    uint8_t *row;

    wf_head = (uint8_t)((wf_head + 1) % SPECTRUM_WF_ROWS);
    row = wf[wf_head];
    for (uint8_t i = 0; i < count; i++)
    {
        int lvl = live_dbm[i] - SPECTRUM_FLOOR_DBM;

        if (lvl < 0)
            lvl = 0;
        if (lvl > 255)
            lvl = 255;
        row[i] = (uint8_t)lvl;
    }
    if (wf_rows < SPECTRUM_WF_ROWS)
        wf_rows++;
}

/* Slide every waterfall row like the bars, empty cells coming in. */
static void wf_slide(int bins)
{
    int n = count;

    for (uint8_t r = 0; r < wf_rows; r++)
    {
        uint8_t *row = wf[(wf_head + SPECTRUM_WF_ROWS - r) %
                          SPECTRUM_WF_ROWS];

        if (bins > 0)
        {
            memmove(row, row + bins, (size_t)(n - bins));
            memset(row + n - bins, 0, (size_t)bins);
        }
        else
        {
            memmove(row - bins, row, (size_t)(n + bins));
            memset(row, 0, (size_t)(-bins));
        }
    }
}

static uint8_t index_of_step(freq_t step)
{
    for (size_t i = 0; i < n_freq_steps; i++)
    {
        if (freq_steps[i] == step)
            return (uint8_t)i;
    }
    return FREQ_STEP_DEFAULT;
}

void spectrum_slide(int16_t *v, uint8_t n, int bins, int16_t fill)
{
    int from = 0;
    int to = n;

    if (bins > 0 && bins < n)
    {
        from = n - bins;
        memmove(v, v + bins, (size_t)from * sizeof(v[0]));
    }
    else if (bins <= 0 && bins > -(int)n)
    {
        to = -bins;
        memmove(v + to, v, (size_t)(n - to) * sizeof(v[0]));
    }
    for (int i = from; i < to; i++)
        v[i] = fill;
}

static void slide_bins(int bins)
{
    int n = count;

    if (bins == 0 || n == 0)
        return;
    if (bins >= n || bins <= -n)
    {
        clear_bins();
        return;
    }

    spectrum_slide(live_dbm, count, bins, SPECTRUM_FLOOR_DBM);
    spectrum_slide(peak_dbm, count, bins, SPECTRUM_FLOOR_DBM);
    wf_slide(bins);
    memset(sql_skip, 0, sizeof(sql_skip));
    epoch++;
}

#ifndef SPECTRUM_TUNES_RADIO
/*
 * The emulator RSSI does not depend on frequency. Carriers drift with
 * time so the bars keep moving for as long as the sweep runs.
 */
static rssi_t demo_offset(freq_t freq)
{
    uint32_t k = (freq / 12500u) % 80u;
    uint32_t drift = (uint32_t)((getTick() / 250) % 80u);
    uint32_t d = (k + 80u - drift) % 80u;

    if (d < 4)
        return (rssi_t)(40 - (int)d * 6);
    if (d > 28 && d < 34)
        return 20;
    return (rssi_t)((d % 5) - 2);
}

/* Transmitters that stay in place, for the close call search. */
static rssi_t demo_level(freq_t freq)
{
    static const struct
    {
        freq_t freq;
        rssi_t dbm;
    }
    tx[] = { { 145500000, -62 }, { 137100000, -84 }, { 401000000, -48 } };

    for (size_t i = 0; i < sizeof(tx) / sizeof(tx[0]); i++)
    {
        freq_t d = (freq > tx[i].freq) ? freq - tx[i].freq
                                       : tx[i].freq - freq;

        if (d <= 12500)
            return tx[i].dbm;
    }
    return -118 + (rssi_t)((freq / 6250) % 3);
}
#endif

freq_t spectrum_bin_freq(freq_t center, freq_t step, uint8_t n,
                         uint8_t index)
{
    int32_t mid;
    int32_t off;
    int64_t freq;

    if (n == 0)
        return center;

    mid = (int32_t)(n / 2);
    off = (int32_t)index - mid;
    freq = (int64_t)center + freq_step_span(step, off);
    if (freq < 0)
        return 0;
    if (freq > 0xffffffffLL)
        return 0xffffffffu;
    return (freq_t)freq;
}

bool spectrum_freq_in_limits(freq_t freq, bool vhf, uint16_t vhf_min,
                             uint16_t vhf_max, bool uhf, uint16_t uhf_min,
                             uint16_t uhf_max)
{
    uint64_t f = freq;

    if (vhf && f >= (uint64_t)vhf_min * 1000000ull &&
        f <= (uint64_t)vhf_max * 1000000ull)
        return true;
    if (uhf && f >= (uint64_t)uhf_min * 1000000ull &&
        f <= (uint64_t)uhf_max * 1000000ull)
        return true;
    return false;
}

static bool freq_in_band(freq_t freq)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    return freq_rx_allowed(freq, state.settings.extendedRx);
#else
    const hwInfo_t *hw = platform_getHwInfo();

    return spectrum_freq_in_limits(freq, hw->vhf_band, hw->vhf_minFreq,
                                   hw->vhf_maxFreq, hw->uhf_band,
                                   hw->uhf_minFreq, hw->uhf_maxFreq);
#endif
}

void spectrum_start(freq_t center, freq_t step, uint8_t bins)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    count = spectrum_bins_sanitize(bins);
    center_freq = center;
    step_hz = step ? step : 12500;
    list_mode = false;
    list_wide = false;
    active = true;
    starts++;
    holding = false;
    park_due = false;
    af_muted = false;
    auto_hold = false;
    sql_dbm = 0;
    col_modes = false;
    clear_bins();
    pthread_mutex_unlock(&lock);
}

static void copy_list(const freq_t *freqs, uint8_t n)
{
    if (n == 0)
        n = 1;
    if (n > SPECTRUM_BINS_MAX)
        n = SPECTRUM_BINS_MAX;
    count = n;
    for (uint8_t i = 0; i < n; i++)
        list_freq[i] = freqs[i];
    center_freq = list_freq[n / 2];
}

void spectrum_start_list(const freq_t *freqs, uint8_t n)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    copy_list(freqs, n);
    list_mode = true;
    list_wide = false;
    active = true;
    starts++;
    holding = false;
    park_due = false;
    af_muted = false;
    auto_hold = false;
    sql_dbm = 0;
    col_modes = false;
    clear_bins();
    pthread_mutex_unlock(&lock);
}

void spectrum_set_list(const freq_t *freqs, uint8_t n, int shift)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (n != count || shift >= (int)n || shift <= -(int)n)
    {
        copy_list(freqs, n);
        clear_bins();
    }
    else
    {
        copy_list(freqs, n);
        slide_bins(shift);
    }
    list_mode = true;
    end_auto_hold();
    if (holding)
        park_due = true;
    pthread_mutex_unlock(&lock);
}

void spectrum_set_list_wide(bool wide)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    list_wide = wide;
    pthread_mutex_unlock(&lock);
}

uint32_t spectrum_sweeps(void)
{
    uint32_t n;

    ensure_lock();
    pthread_mutex_lock(&lock);
    n = sweeps;
    pthread_mutex_unlock(&lock);
    return n;
}

uint32_t spectrum_starts(void)
{
    uint32_t n;

    ensure_lock();
    pthread_mutex_lock(&lock);
    n = starts;
    pthread_mutex_unlock(&lock);
    return n;
}

bool spectrum_is_list(void)
{
    bool on;

    ensure_lock();
    pthread_mutex_lock(&lock);
    on = active && list_mode;
    pthread_mutex_unlock(&lock);
    return on;
}

void spectrum_set_bins(uint8_t bins)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    count = spectrum_bins_sanitize(bins);
    end_auto_hold();
    clear_bins();
    pthread_mutex_unlock(&lock);
}

void spectrum_stop(void)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    active = false;
    holding = false;
    auto_hold = false;
    sql_dbm = 0;
    park_due = false;
    af_muted = false;
    epoch++;
    pthread_mutex_unlock(&lock);
}

bool spectrum_is_active(void)
{
    bool on;

    ensure_lock();
    pthread_mutex_lock(&lock);
    on = active;
    pthread_mutex_unlock(&lock);
    return on;
}

bool spectrum_is_hold(void)
{
    bool on;

    ensure_lock();
    pthread_mutex_lock(&lock);
    on = holding;
    pthread_mutex_unlock(&lock);
    return on;
}

void spectrum_set_hold(bool hold)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (holding != hold)
    {
        /*
         * Released by hand while the bar held a column: that column
         * keeps quiet until its signal drops, the sweep goes on.
         */
        if (!hold && auto_hold && listen_index < SPECTRUM_BINS_MAX)
            sql_skip[listen_index] = true;
        holding = hold;
        auto_hold = false;
        listen_index = (uint8_t)(count / 2);
        tuned_valid = false;
        if (hold)
            park_due = true;
        else
            af_muted = false;
    }
    pthread_mutex_unlock(&lock);
}

void spectrum_set_center(freq_t center)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (center != center_freq)
        end_auto_hold();
    if (center != center_freq && step_hz != 0)
    {
        int64_t delta = (int64_t)center - (int64_t)center_freq;
        int32_t bins;

        if (freq_step_count(step_hz, delta, &bins))
            slide_bins((int)bins);
        else
            clear_bins();
    }
    center_freq = center;
    if (holding)
        park_due = true;
    pthread_mutex_unlock(&lock);
}

freq_t spectrum_get_center(void)
{
    freq_t center;

    ensure_lock();
    pthread_mutex_lock(&lock);
    center = center_freq;
    pthread_mutex_unlock(&lock);
    return center;
}

freq_t spectrum_get_step(void)
{
    freq_t step;

    ensure_lock();
    pthread_mutex_lock(&lock);
    step = step_hz;
    pthread_mutex_unlock(&lock);
    return step;
}

void spectrum_step_up(void)
{
    uint8_t idx;

    ensure_lock();
    pthread_mutex_lock(&lock);
    idx = index_of_step(step_hz);
    idx = (uint8_t)((idx + 1) % n_freq_steps);
    step_hz = freq_steps[idx];
    end_auto_hold();
    clear_bins();
    pthread_mutex_unlock(&lock);
}

void spectrum_step_down(void)
{
    uint8_t idx;

    ensure_lock();
    pthread_mutex_lock(&lock);
    idx = index_of_step(step_hz);
    idx = (uint8_t)((idx + n_freq_steps - 1) % n_freq_steps);
    step_hz = freq_steps[idx];
    end_auto_hold();
    clear_bins();
    pthread_mutex_unlock(&lock);
}

uint8_t spectrum_bin_count(void)
{
    uint8_t n;

    ensure_lock();
    pthread_mutex_lock(&lock);
    n = count;
    pthread_mutex_unlock(&lock);
    return n;
}

uint8_t spectrum_scan_pos(void)
{
    uint8_t index;

    ensure_lock();
    pthread_mutex_lock(&lock);
    index = scan_index;
    pthread_mutex_unlock(&lock);
    return index;
}

void spectrum_copy(int16_t *live, int16_t *peak, uint8_t n)
{
    uint8_t i;

    ensure_lock();
    pthread_mutex_lock(&lock);
    if (n > count)
        n = count;
    for (i = 0; i < n; i++)
    {
        if (live != NULL)
            live[i] = live_dbm[i];
        if (peak != NULL)
            peak[i] = peak_dbm[i];
    }
    pthread_mutex_unlock(&lock);
}

static void decay_peaks(void)
{
    for (uint8_t i = 0; i < count; i++)
    {
        if (peak_dbm[i] > SPECTRUM_FLOOR_DBM + SPECTRUM_PEAK_DECAY_DB)
            peak_dbm[i] = (int16_t)(peak_dbm[i] - SPECTRUM_PEAK_DECAY_DB);
        else
            peak_dbm[i] = SPECTRUM_FLOOR_DBM;
    }
}

static void write_sample(uint32_t seen, uint8_t index, rssi_t sample)
{
    pthread_mutex_lock(&lock);
    if (active && !holding && seen == epoch && index < count)
    {
        if (index == 0)
            decay_peaks();
        if (sample > 32767)
            sample = 32767;
        if (sample < -32768)
            sample = -32768;
        live_dbm[index] = (int16_t)sample;
        if (live_dbm[index] > peak_dbm[index])
            peak_dbm[index] = live_dbm[index];
        scan_index = (uint8_t)((index + 1) % count);
        if (scan_index == 0)
        {
            sweeps++;
            wf_push();
        }
        if (sql_dbm != 0)
        {
            if (sql_skip[index] &&
                sample < sql_dbm - SPECTRUM_SQL_HYST_DB)
                sql_skip[index] = false;
            if (!sql_skip[index] && sample >= sql_dbm &&
                sample > SPECTRUM_FLOOR_DBM)
            {
                /* Over the bar: listen to it, the sweep stops here. */
                holding = true;
                auto_hold = true;
                listen_index = index;
                park_due = true;
                hold_armed = false;
                hold_heard = false;
                tuned_valid = false;
            }
        }
    }
    pthread_mutex_unlock(&lock);
}

/*
 * Radios without a fast retune: every bin goes through radio_enableRx().
 */
__attribute__((weak)) bool radio_tuneRxFast(void)
{
    return false;
}

#ifdef SPECTRUM_TUNES_RADIO
/* From one quiet column to another: no level on its way up or down. */
static bool quiet_step(rssi_t level)
{
    rssi_t d = level - last_level;

    return last_level != NO_LEVEL &&
           last_level <= low_level + SPECTRUM_FAST_QUIET_DB &&
           d >= -SPECTRUM_FAST_NEAR_DB && d <= SPECTRUM_FAST_NEAR_DB;
}

/* Lowest levels of the band: down at once, up 1 dB every 8 columns. */
static void track_low(rssi_t level)
{
    if (low_level == NO_LEVEL || level <= low_level)
    {
        low_level = level;
        low_age = 0;
    }
    else if (++low_age >= 8)
    {
        low_level++;
        low_age = 0;
    }
}

/*
 * RSSI once it has settled. The BK4819 measurement follows a retune with
 * a lag of several ms, on both sides of a strong signal and after a
 * restart: read too soon, a column showed part of the previous one and
 * the first ones of a sweep were under the noise.
 */
static rssi_t settled_rssi(void)
{
    rssi_t cur = radio_getRssi();
    rssi_t lo = cur;
    rssi_t hi = cur;
    int run = 0;

    for (int t = 0; t < SPECTRUM_FAST_WAIT_STEPS; t++)
    {
        delayUs(SPECTRUM_FAST_WAIT_US);
        cur = radio_getRssi();
        if (cur < lo)
            lo = cur;
        if (cur > hi)
            hi = cur;
        run++;
        if (hi - lo > SPECTRUM_FAST_AGREE_DB || hi > 0)
        {
            lo = cur;
            hi = cur;
            run = 0;
            continue;
        }
        if (run >= (quiet_step(cur) ? 1 : SPECTRUM_FAST_WINDOW))
            break;
    }
    last_level = cur;
    if (cur <= 0)
        track_low(cur);
    return cur;
}
#endif

/*
 * Level on st->rxFrequency once the receiver is there: a retune alone, or
 * the receiver tuned in full.
 */
static rssi_t tune_and_read(rtxStatus_t *st, bool mute, bool full)
{
    rssi_t sample;

    /*
     * Linux logs every enableRx(). A sweep would flood the console and
     * stall the UI, and the emulator does not tune anyway.
     */
#ifdef SPECTRUM_TUNES_RADIO
    if (mute)
    {
        radio_disableAfOutput();
        pthread_mutex_lock(&lock);
        af_muted = true;
        pthread_mutex_unlock(&lock);
    }
    if (!full && radio_tuneRxFast())
    {
        delayUs(SPECTRUM_FAST_SETTLE_US);
        sample = settled_rssi();
    }
    else
    {
        radio_enableRx();
        st->opStatus = RX;
        tuned_valid = true;
        last_level = NO_LEVEL;
        low_level = NO_LEVEL;
        delayMs(SPECTRUM_SETTLE_MS);
        /* A radio that retunes fast has its RSSI restarted: wait for it. */
        if (radio_tuneRxFast())
        {
            delayMs(SPECTRUM_RESTART_MS);
            sample = settled_rssi();
        }
        else
            sample = radio_getRssi();
    }
    if (sample > 0)
    {
        delayMs(2);
        sample = radio_getRssi();
    }
    if (sample > 0)
        sample = SPECTRUM_FLOOR_DBM;
#else
    (void)mute;
    (void)full;
    delayMs(SPECTRUM_SETTLE_MS);
    sample = radio_getRssi();
    sample += demo_offset(st->rxFrequency);
#endif

    return sample;
}

rssi_t spectrum_probe(rtxStatus_t *st)
{
    bool mute;
    bool full;

    ensure_lock();
    pthread_mutex_lock(&lock);
    mute = !af_muted;
    full = !tuned_valid;
    pthread_mutex_unlock(&lock);
#ifdef SPECTRUM_TUNES_RADIO
    return tune_and_read(st, mute, full);
#else
    (void)mute;
    (void)full;
    delayMs(SPECTRUM_SETTLE_MS);
    return demo_level(st->rxFrequency);
#endif
}

/*
 * One bin measured. Returns false when the sweep must give the RTX
 * thread back: stopped, held, nothing to probe.
 */
static bool hop_one(rtxStatus_t *st)
{
    freq_t freq;
    uint8_t index;
    uint32_t seen;
    bool mute;
    bool full;
    bool wide;
    rssi_t sample;

    pthread_mutex_lock(&lock);
    if (!active || holding || count == 0)
    {
        pthread_mutex_unlock(&lock);
        return false;
    }
    index = scan_index;
    seen = epoch;
    mute = !af_muted;
    freq = list_mode ? list_freq[index]
                     : spectrum_bin_freq(center_freq, step_hz, count, index);
    wide = list_mode && list_wide;
    if (wide && st->bandwidth == BW_6_25)
    {
        st->bandwidth = BW_12_5;
        width_kept = true;
        tuned_valid = false;
    }
    else if (!wide && width_kept)
    {
        st->bandwidth = BW_6_25;
        width_kept = false;
        tuned_valid = false;
    }
    full = !tuned_valid;
    pthread_mutex_unlock(&lock);

    if (freq == 0 || !freq_in_band(freq))
    {
        write_sample(seen, index, SPECTRUM_FLOOR_DBM);
        /*
         * Let the other threads run: a list with nothing to probe (all
         * excluded) would else spin the RTX thread and hang the radio.
         */
        delayMs(1);
        return false;
    }

    st->rxFrequency = freq;
    st->txDisable = 1;
    st->rxToneEn = 0;
    st->txToneEn = 0;
    st->toneEn = false;
    st->opMode = OPMODE_FM;

    sample = tune_and_read(st, mute, full);
    write_sample(seen, index, sample);
    return true;
}

void spectrum_hop(rtxStatus_t *st)
{
    ensure_lock();
    for (uint8_t i = 0; i < SPECTRUM_HOPS_PER_CALL; i++)
    {
        if (!hop_one(st))
            break;
    }
}

uint8_t spectrum_wf_rows(void)
{
    uint8_t n;

    ensure_lock();
    pthread_mutex_lock(&lock);
    n = wf_rows;
    pthread_mutex_unlock(&lock);
    return n;
}

bool spectrum_wf_row(uint8_t age, uint8_t *dst, uint8_t n)
{
    bool ok;

    ensure_lock();
    pthread_mutex_lock(&lock);
    ok = age < wf_rows;
    if (ok)
    {
        if (n > count)
            n = count;
        memcpy(dst, wf[(wf_head + SPECTRUM_WF_ROWS - age) % SPECTRUM_WF_ROWS],
               n);
    }
    pthread_mutex_unlock(&lock);
    return ok;
}

uint8_t spectrum_listen_of(uint8_t mode, bool any_params)
{
#ifndef CONFIG_DVAUTO
    (void)any_params;
#endif
    switch (mode)
    {
        case OPMODE_FM:
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
            return mode;
#ifdef CONFIG_DVAUTO
        /*
         * Without the channel's own settings (another channel of the
         * list), the Auto monitor: every D-STAR, NXDN, C4FM, DMR and
         * M17 call, whatever its RAN, colour code or talkgroup.
         */
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_YSF:
        case OPMODE_DMR:
        case OPMODE_M17:
        case OPMODE_AUTO:
            return any_params ? OPMODE_AUTO : mode;
#else
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_YSF:
        case OPMODE_DMR:
        case OPMODE_M17:
        case OPMODE_AUTO:
#endif
        case OPMODE_DPMR:
        case OPMODE_P25:
            return mode;
        default:
            /* TETRA: its receiver follows a network. */
            return OPMODE_FM;
    }
}

void spectrum_set_listen_mode(uint8_t mode)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    listen_mode = spectrum_listen_of(mode, false);
    pthread_mutex_unlock(&lock);
}

void spectrum_set_list_modes(const uint8_t *modes, uint8_t n)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (n > SPECTRUM_BINS_MAX)
        n = SPECTRUM_BINS_MAX;
    for (uint8_t i = 0; i < SPECTRUM_BINS_MAX; i++)
        col_mode[i] = (i < n) ? spectrum_listen_of(modes[i], true)
                              : OPMODE_FM;
    col_modes = n > 0;
    pthread_mutex_unlock(&lock);
}

/* Mode heard on a column, under the lock. */
static uint8_t mode_of(uint8_t index)
{
    /*
     * A list of memory channels: each column its channel's mode. The
     * receiver still has the settings of the channel the spectrum came
     * from, so a digital channel is heard through the Auto monitor.
     */
    if (list_mode && col_modes && index < count)
        return col_mode[index];
    return listen_mode;
}

uint8_t spectrum_rx_mode(void)
{
    uint8_t m;

    ensure_lock();
    pthread_mutex_lock(&lock);
    m = holding ? mode_of(listen_index) : OPMODE_FM;
    pthread_mutex_unlock(&lock);
    return m;
}

void spectrum_set_sql(int16_t dbm)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (dbm < SPECTRUM_FLOOR_DBM || dbm > SPECTRUM_CEIL_DBM)
        dbm = 0;
    sql_dbm = dbm;
    if (dbm == 0)
        end_auto_hold();
    pthread_mutex_unlock(&lock);
}

int16_t spectrum_get_sql(void)
{
    int16_t v;

    ensure_lock();
    pthread_mutex_lock(&lock);
    v = sql_dbm;
    pthread_mutex_unlock(&lock);
    return v;
}

bool spectrum_is_auto_hold(void)
{
    bool on;

    ensure_lock();
    pthread_mutex_lock(&lock);
    on = active && holding && auto_hold;
    pthread_mutex_unlock(&lock);
    return on;
}

uint8_t spectrum_hold_index(void)
{
    uint8_t i;

    ensure_lock();
    pthread_mutex_lock(&lock);
    i = (holding && auto_hold) ? listen_index : (uint8_t)(count / 2);
    pthread_mutex_unlock(&lock);
    return i;
}

bool spectrum_hold_check(rssi_t rssi, long long now)
{
    bool released = false;

    ensure_lock();
    pthread_mutex_lock(&lock);
    if (active && holding && auto_hold && !park_due)
    {
        long long limit;

        if (!hold_armed)
        {
            hold_armed = true;
            hold_heard = false;
            hold_last = now;
        }
        if (rssi <= 0 && sql_dbm != 0 &&
            rssi >= sql_dbm - SPECTRUM_SQL_HYST_DB)
        {
            hold_heard = true;
            hold_last = now;
        }
        /*
         * Not seen once tuned: a false peak, the sweep goes on at once.
         * Else the end of the call: gone for the hang time.
         */
        limit = hold_heard ? SPECTRUM_SQL_HANG_MS : SPECTRUM_SQL_CONFIRM_MS;
        if (now - hold_last >= limit)
        {
            auto_hold = false;
            holding = false;
            af_muted = false;
            tuned_valid = false;
            hold_armed = false;
            released = true;
        }
    }
    pthread_mutex_unlock(&lock);
    return released;
}

void spectrum_rx_restarted(bool new_channel)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    tuned_valid = false;
    /* The configuration has its channel's own width again. */
    if (new_channel)
        width_kept = false;
    /* ... and its frequency: go back to the one listened to. */
    if (new_channel && active && holding && list_mode)
        park_due = true;
    pthread_mutex_unlock(&lock);
}

void spectrum_hold_sample(rssi_t rssi)
{
    ensure_lock();
    pthread_mutex_lock(&lock);
    if (active && holding && !park_due && listen_index < count && rssi <= 0)
    {
        if (rssi < SPECTRUM_FLOOR_DBM)
            rssi = SPECTRUM_FLOOR_DBM;
        live_dbm[listen_index] = (int16_t)rssi;
        if (live_dbm[listen_index] > peak_dbm[listen_index])
            peak_dbm[listen_index] = live_dbm[listen_index];
    }
    pthread_mutex_unlock(&lock);
}

bool spectrum_park(rtxStatus_t *st)
{
    freq_t center;
    uint8_t mode;
    bool due;

    ensure_lock();
    pthread_mutex_lock(&lock);
    due = park_due && active && holding;
    if (!auto_hold || listen_index >= count)
        listen_index = (uint8_t)(count / 2);
    center = list_mode ? list_freq[listen_index]
                       : spectrum_bin_freq(center_freq, step_hz, count,
                                           listen_index);
    mode = mode_of(listen_index);
    if (due)
    {
        park_due = false;
        af_muted = false;
        hold_armed = false;
    }
    pthread_mutex_unlock(&lock);

    if (!due || center == 0)
        return false;

    if (width_kept)
    {
        st->bandwidth = BW_6_25;
        width_kept = false;
    }

    st->rxFrequency = center;
    st->txDisable = 1;
    st->rxToneEn = 0;
    st->txToneEn = 0;
    st->toneEn = false;
    st->opMode = mode;
    radio_enableRx();
    st->opStatus = RX;
    tuned_valid = false;
#ifdef SPECTRUM_TUNES_RADIO
    /* The RSSI restarts with the receiver. */
    delayMs(SPECTRUM_SETTLE_MS + SPECTRUM_RESTART_MS);
#endif
    return true;
}
