/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan.h"
#include "core/dual_watch.h"
#include "core/freq_limits.h"
#include "core/mem_list.h"
#include "core/spectrum.h"
#include "core/state.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "rtx/rtx.h"
#include <string.h>

/*
 * The scan probes a batch of SCAN_BATCH entries with the spectrum's
 * table sweep (RSSI only, in the RTX thread), then decides with
 * scan_fsm. A candidate is loaded as a real channel and must show a
 * valid signal, read the same way dual watch reads activity.
 */

static scanFsm_t fsm;
static bool      on;
static bool      dual;
static bool      scan_side_b;
static bool      mem_src;
static bool      (*valid_ch)(const channel_t *ch);

static channel_t home;
static bool      home_is_mem;
static uint16_t  home_index;

static freq_t    vfo_lo;
static freq_t    vfo_step;

static freq_t    batch_freq[SCAN_BATCH];
static uint16_t  batch_first;
static uint16_t  batch_len;
static uint32_t  batch_sweeps;

static uint16_t  name_pos = 0xffff;
static char      name_buf[CPS_STR_SIZE];

static uint16_t wrap(uint32_t entry)
{
    return (uint16_t)(fsm.total ? entry % fsm.total : 0);
}

static freq_t entry_freq(uint16_t e)
{
    if (mem_src)
        return mem_list.freq[e];
    return vfo_lo + (freq_t)e * vfo_step;
}

static bool keep_for_scan(const channel_t *ch)
{
#ifdef CONFIG_TETRA
    /* The TETRA control channel never goes quiet: not scanned yet. */
    if (ch->mode == OPMODE_TETRA)
        return false;
#endif
    return (valid_ch == NULL) || valid_ch(ch);
}

/* Squelch level as a threshold in dBm, the formula of OpMode_FM. */
static int16_t threshold(void)
{
    return (int16_t)(-127 + (state.settings.sqlLevel * 66) / 15 + 1);
}

/* Noise floor measured during the sweep, smoothed over the batches. */
static bool      floor_known;
static int16_t   floor_dbm;

/* Digital modes but Auto: no squelch, decoded below the FM threshold. */
static bool mode_is_dv(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_DMR:
        case OPMODE_M17:
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_DPMR:
        case OPMODE_YSF:
            return true;
        default:
            return false;
    }
}

static uint8_t entry_mode(uint16_t e)
{
    if (mem_src)
        return mem_list.mode[e];
    return home.mode;
}

/* Thresholds of a probed batch, after the floor update. */
static void batch_thresholds(const int16_t *live, int16_t *thr)
{
    int16_t fm = threshold();
    int16_t b;

    if (scan_fsm_floor(&fsm, live, batch_len, batch_first,
                       SCAN_FLOOR_MIN_SLOTS, &b))
    {
        floor_dbm = floor_known ? (int16_t)((3 * floor_dbm + b) / 4) : b;
        floor_known = true;
    }
    for (uint16_t i = 0; i < batch_len; i++)
    {
        uint16_t e = wrap((uint32_t)batch_first + i);

        thr[i] = mode_is_dv(entry_mode(e))
               ? scan_fsm_dv_threshold(fm, floor_known, floor_dbm,
                                       SCAN_DV_FLOOR_MARGIN_DB,
                                       SCAN_DV_LOWEST_DBM,
                                       SCAN_DV_DEFAULT_DBM)
               : fm;
    }
}

static uint32_t confirm_ms(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_FM:
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
            return SCAN_CONFIRM_ANALOG_MS;
#ifdef CONFIG_M17
        case OPMODE_M17:
            return SCAN_CONFIRM_M17_MS;
#endif
        default:
            return SCAN_CONFIRM_DV_MS;
    }
}

bool scan_on_scan_side(void)
{
    return !dual || state.dw_side_b == scan_side_b;
}

/* Give the receiver back to the scanned side. */
static void scan_side(bool *sync_rtx)
{
    if (scan_on_scan_side())
        return;
    dual_watch_swap(sync_rtx);
    *sync_rtx = true;
}

static uint32_t watch_ms(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_FM:
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
            return SCAN_WATCH_ANALOG_MS;
        default:
            return SCAN_WATCH_DV_MS;
    }
}

/*
 * Amateur bands a VFO scan can cover whole (IARU region 1). Outside
 * them the band setting falls back to +-5 MHz.
 */
static const struct { freq_t lo; freq_t hi; } ham_bands[] =
{
    {   28000000u,   29700000u },
    {   50000000u,   52000000u },
    {  144000000u,  146000000u },
    {  430000000u,  440000000u },
    { 1240000000u, 1300000000u },
};

static uint32_t resume_ms(void)
{
    switch (state.settings.scan_resume)
    {
        case SCAN_RESUME_2S:
            return SCAN_RESUME_SHORT_MS;
        case SCAN_RESUME_NEVER:
            return 0;
        default:
            return SCAN_RESUME_LONG_MS;
    }
}

/* Lowest and highest frequency of a VFO scan around f. */
static void vfo_bounds(freq_t f, freq_t *lo, freq_t *hi)
{
    uint32_t span = SCAN_SPAN_SMALL_HZ;

    if (state.settings.scan_range == SCAN_RANGE_BAND)
    {
        for (size_t i = 0; i < sizeof(ham_bands) / sizeof(ham_bands[0]);
             i++)
        {
            if (f >= ham_bands[i].lo && f <= ham_bands[i].hi)
            {
                *lo = ham_bands[i].lo;
                *hi = ham_bands[i].hi;
                return;
            }
        }
        span = SCAN_SPAN_LARGE_HZ;
    }
    else if (state.settings.scan_range == SCAN_RANGE_5MHZ)
        span = SCAN_SPAN_LARGE_HZ;

    *lo = (f > span) ? f - span : 0;
    *hi = (f < 0xffffffffu - span) ? f + span : 0xffffffffu;
}

static void go_home(void)
{
    state.channel = home;
    state.channel_is_mem = home_is_mem;
    state.channel_index = home_index;
}

static void start_batch(void)
{
    uint16_t n = (fsm.total < SCAN_BATCH) ? fsm.total : SCAN_BATCH;

    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t e = wrap((uint32_t)fsm.next + i);

        batch_freq[i] = scan_fsm_skipped(&fsm, e) ? 0 : entry_freq(e);
    }
    batch_first = fsm.next;
    batch_len = n;
    spectrum_start_list(batch_freq, (uint8_t)n);
    batch_sweeps = spectrum_sweeps();
}

static void listen(void)
{
    channel_t ch;

    spectrum_stop();
    if (mem_src)
    {
        if (mem_list_read(&mem_list, fsm.cur, &ch) != 0)
            ch = home;
        state.channel = ch;
        state.channel_is_mem = true;
        state.channel_index = mem_list.sel[fsm.cur];
    }
    else
    {
        freq_t f = entry_freq(fsm.cur);

        ch = home;
        ch.rx_frequency = f;
        ch.tx_frequency = (freq_t)((int64_t)f + (int64_t)home.tx_frequency -
                                   (int64_t)home.rx_frequency);
        state.channel = ch;
    }
    fsm.confirm_ms = confirm_ms(state.channel.mode);
}

static void act(scanAction_t a, bool *sync_rtx)
{
    if (a == SCAN_ACT_WATCH)
    {
        /* Leave the scanned side as it is, listen to the other one. */
        spectrum_stop();
        dual_watch_swap(sync_rtx);
        *sync_rtx = true;
        return;
    }
    if (a != SCAN_ACT_NONE)
        scan_side(sync_rtx);

    switch (a)
    {
        case SCAN_ACT_UNWATCH:
            /* The scanned side was kept in dw_channel, whole. */
            if (fsm.phase == SCAN_SWEEP)
            {
                go_home();
                start_batch();
            }
            *sync_rtx = true;
            break;
        case SCAN_ACT_SWEEP:
            go_home();
            start_batch();
            break;
        case SCAN_ACT_LISTEN:
            listen();
            *sync_rtx = true;
            break;
        case SCAN_ACT_HOME:
            spectrum_stop();
            go_home();
            *sync_rtx = true;
            break;
        default:
            break;
    }
}

bool scan_start(bool (*valid)(const channel_t *ch), bool *sync_rtx)
{
    uint16_t total;
    uint16_t first;

    if (on)
        return true;
    if (spectrum_is_active())
        return false;

    /* Dual watch: scan the focused side, which takes the receiver. */
    dual = state.settings.dual_watch;
    scan_side_b = state.dw_focus_b;
    if (dual && !scan_on_scan_side())
    {
        dual_watch_swap(sync_rtx);
        *sync_rtx = true;
    }
#ifdef CONFIG_TETRA
    if (!state.channel_is_mem && state.channel.mode == OPMODE_TETRA)
        return false;
#endif

    valid_ch = valid;
    home = state.channel;
    home_is_mem = state.channel_is_mem;
    home_index = state.channel_index;
    mem_src = home_is_mem;

    if (mem_src)
    {
        uint16_t pos = 0;

        total = mem_list_build(&mem_list, state.bank_enabled, state.bank,
                               home_index, &pos, keep_for_scan);
        first = (uint16_t)(pos + 1);
    }
    else
    {
        freq_t lo, hi, f = home.rx_frequency;
        uint32_t below, above;
        bool ext = state.settings.extendedRx;

        vfo_step = freq_steps[state.step_index];
        if (vfo_step == 0)
            vfo_step = 12500;
        vfo_bounds(f, &lo, &hi);

        /* Steps on each side, on the VFO grid, inside what RX allows. */
        below = (f - lo) / vfo_step;
        above = (hi - f) / vfo_step;
        while (below > 0 && !freq_rx_allowed(f - below * vfo_step, ext))
            below--;
        while (above > 0 && !freq_rx_allowed(f + above * vfo_step, ext))
            above--;

        /* A list too long keeps the part around the VFO. */
        while (below + above + 1 > SCAN_LIST_MAX)
        {
            if (below > above)
                below--;
            else
                above--;
        }
        vfo_lo = f - below * vfo_step;
        total = (uint16_t)(below + above + 1);
        first = (uint16_t)(below + 1);
    }

    if (scan_fsm_start(&fsm, total, first, resume_ms(),
                       state.settings.scan_carrier != 0,
                       getTick()) != SCAN_ACT_SWEEP)
        return false;
    if (dual)
        scan_fsm_set_dual(&fsm, watch_ms(state.dw_channel.mode),
                          dual_watch_hold_ms());
    on = true;
    floor_known = false;
    name_pos = 0xffff;
    start_batch();
    return true;
}

void scan_stop(bool keep, bool *sync_rtx)
{
    if (!on)
        return;
    spectrum_stop();
    scan_side(sync_rtx);
    if (keep && (fsm.phase == SCAN_HOLD || fsm.phase == SCAN_CONFIRM))
    {
        /* The VFO snapshot stays the VFO the scan started from. */
        if (state.channel_is_mem && !home_is_mem)
            state.vfo_channel = home;
        else if (!state.channel_is_mem)
            state.vfo_channel = state.channel;
    }
    else
        go_home();
    on = false;
    fsm.phase = SCAN_OFF;
    if (dual)
        dual_watch_note_activity();
    state.txDisable = !freq_mode_tx_allowed(state.channel.mode);
    *sync_rtx = true;
}

bool scan_is_on(void)
{
    return on;
}

void scan_next(bool exclude)
{
    bool unused = false;

    if (!on)
        return;
    act(scan_fsm_next(&fsm, exclude), &unused);
}

void scan_task(bool *sync_rtx)
{
    scanInput_t in;
    static int16_t live[SCAN_BATCH];
    static int16_t thr[SCAN_BATCH];

    if (!on)
        return;

    memset(&in, 0, sizeof(in));
    in.now = getTick();
    in.ptt = platform_getPttStatus();
    in.hit = -1;
    if (fsm.watching)
        in.w_active = dual_watch_rx_active();
    else if (fsm.phase == SCAN_CONFIRM || fsm.phase == SCAN_HOLD)
        in.active = dual_watch_rx_active();
    if (fsm.phase == SCAN_SWEEP && !fsm.watching &&
        spectrum_sweeps() != batch_sweeps)
    {
        spectrum_copy(live, NULL, (uint8_t)batch_len);
        in.batch_done = true;
        in.batch_len = batch_len;
        batch_thresholds(live, thr);
        in.hit = scan_fsm_pick_each(&fsm, live, batch_len, batch_first,
                                    thr);
    }
    act(scan_fsm_step(&fsm, &in), sync_rtx);

    /*
     * No TX on a candidate that is not confirmed yet: PTT first brings
     * the radio back home. The RTX sweep already blocks TX.
     */
    {
        bool block = (fsm.phase == SCAN_CONFIRM);
        bool want = block || !freq_mode_tx_allowed(state.channel.mode);

        if (state.txDisable != want)
        {
            state.txDisable = want;
            *sync_rtx = true;
        }
    }
}

void scan_view(scanView_t *view)
{
    uint16_t e;

    memset(view, 0, sizeof(*view));
    if (!on)
        return;
    view->phase = fsm.phase;
    view->mem = mem_src;
    view->total = fsm.total;
    view->dual = dual;
    view->side_b = scan_side_b;
    view->watching = fsm.watching;
    if (fsm.phase == SCAN_SWEEP && fsm.watching)
        e = fsm.next;
    else if (fsm.phase == SCAN_SWEEP)
        e = wrap((uint32_t)batch_first + spectrum_scan_pos());
    else
        e = fsm.cur;
    view->pos = e;
    view->freq = entry_freq(e);
    if ((fsm.phase == SCAN_HOLD || fsm.phase == SCAN_PAUSE) &&
        fsm.resume_ms != 0)
    {
        long long left = (long long)fsm.resume_ms -
                         (getTick() - fsm.quiet_since);

        if (left > 0)
            view->resume_s = (uint8_t)((left + 999) / 1000);
    }
    if (mem_src)
    {
        if (e != name_pos)
        {
            channel_t ch;

            name_buf[0] = '\0';
            if (mem_list_read(&mem_list, e, &ch) == 0)
                memcpy(name_buf, ch.name, sizeof(name_buf));
            name_buf[sizeof(name_buf) - 1] = '\0';
            name_pos = e;
        }
        memcpy(view->name, name_buf, sizeof(view->name));
    }
}

bool scan_home(const channel_t **ch, bool *is_mem, uint16_t *index)
{
    if (!on)
        return false;
    *ch = &home;
    *is_mem = home_is_mem;
    *index = home_index;
    return true;
}
