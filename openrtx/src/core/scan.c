/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/utils.h"
#include "core/scan.h"
#include "core/chan_plans.h"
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

/*
 * A VFO in a channel plan (Marine, PMR446, CB) scans the plan's
 * channels, in channel order and round from the last to the first, not
 * a frequency range. plan_req is what the UI asked for the next start.
 */
static uint8_t   plan_req = CHPLAN_OFF;
static uint8_t   plan_src = CHPLAN_OFF;

static freq_t    batch_freq[SCAN_BATCH + 1];
static bool      batch_w;       /* last slot: the other dual-watch side */
static uint16_t  batch_first;
static uint16_t  batch_len;
static uint32_t  batch_sweeps;

static uint16_t  name_pos = 0xffff;
static char      name_buf[CPS_STR_SIZE];

/* Batch slot being probed, the other side's slot shown as the last. */
static uint16_t scan_pos(void);

/* Entry i of a batch, in the sweep direction. */
static uint16_t wrap_from(uint16_t first, uint32_t i)
{
    return scan_fsm_entry(&fsm, first, i);
}

static freq_t entry_freq(uint16_t e)
{
    if (mem_src)
        return mem_list.freq[e];
    if (plan_src != CHPLAN_OFF)
        return chanPlan_freq(plan_src, chanPlan_at(plan_src, e));
    return vfo_lo + (freq_t)e * vfo_step;
}

static bool keep_for_scan(const channel_t *ch)
{
    /* TETRA: a DMO channel stops the scan while locked, a TMO cell only
     * on voice (OpMode_TETRA::rxSquelchOpen), within SCAN_CONFIRM_TETRA_MS */
    return (valid_ch == NULL) || valid_ch(ch);
}

/* Squelch level as a threshold in dBm, the formula of OpMode_FM. */
static int16_t threshold(void)
{
    return (int16_t)(sLevelToRssi(state.settings.sqlLevel) + 1);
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
        case OPMODE_P25:
        case OPMODE_TETRA:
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
        uint16_t e = wrap_from(batch_first, i);

        thr[i] = mode_is_dv(entry_mode(e))
               ? scan_fsm_dv_threshold(fm, floor_known, floor_dbm,
                                       SCAN_DV_FLOOR_MARGIN_DB,
                                       SCAN_DV_LOWEST_DBM,
                                       SCAN_DV_DEFAULT_DBM)
               : fm;
    }
}

/*
 * Carrier mode: a digital channel holds while its signal is there, any
 * talkgroup, colour code or NAC (the analog modes have their squelch).
 */
static bool carrier_here(void)
{
    if (!state.settings.scan_carrier || !mode_is_dv(state.channel.mode))
        return false;
    return rtx_getRssi() > scan_fsm_dv_threshold(threshold(), floor_known,
                                                 floor_dbm,
                                                 SCAN_DV_FLOOR_MARGIN_DB,
                                                 SCAN_DV_LOWEST_DBM,
                                                 SCAN_DV_DEFAULT_DBM);
}

static uint32_t confirm_ms(const channel_t *ch)
{
    uint8_t mode = ch->mode;

    switch (mode)
    {
        case OPMODE_FM:
            /* Tone squelch: the decoder needs its own time */
            if (ch->fm.rxToneEn)
                return SCAN_CONFIRM_ANALOG_MS + SCAN_CONFIRM_TONE_MS;
            return SCAN_CONFIRM_ANALOG_MS;
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
            return SCAN_CONFIRM_ANALOG_MS;
#ifdef CONFIG_M17
        case OPMODE_M17:
            return SCAN_CONFIRM_M17_MS;
#endif
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            return SCAN_CONFIRM_TETRA_MS;
#endif
        case OPMODE_DMR:
            return SCAN_CONFIRM_DMR_MS;
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            return SCAN_CONFIRM_P25_MS;
#endif
        default:
            return SCAN_CONFIRM_DV_MS;
    }
}

bool scan_focus_here(void)
{
    return !on || !state.settings.dual_watch ||
           state.dw_focus_b == scan_side_b;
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

/* Range of the VFO scan: 0 = None, else slot + 1 of state.scan_ranges. */
static uint8_t range_sel;

/*
 * Entries of a VFO scan: the selected range on its step (the VFO step
 * when it has none), or with None the whole band the receiver covers
 * around f. The scan starts after f when f is in the list, else at its
 * start, and wraps from the end to the start.
 */
static uint16_t vfo_list(freq_t f, uint16_t *first)
{
    bool ext = state.settings.extendedRx;
    const scanRange_t *r = NULL;
    freq_t lo;
    freq_t hi;
    uint16_t total;

    vfo_step = freq_steps[state.step_index];
    if (vfo_step == 0)
        vfo_step = 12500;
    if (range_sel > 0 && range_sel <= SCAN_RANGE_MAX &&
        scan_range_ok(&state.scan_ranges.r[range_sel - 1]))
        r = &state.scan_ranges.r[range_sel - 1];
    else
        range_sel = 0;

    if (r != NULL)
    {
        if (r->step != 0)
            vfo_step = r->step;
        lo = r->lo;
        hi = r->hi;
    }
    else
    {
        /*
         * Steps on each side inside what RX allows, on the grid of the
         * step (multiples of 12.5 kHz for 12.5 kHz), not on the VFO
         * frequency, which may be off the grid.
         */
        freq_t g = f - f % vfo_step;
        uint32_t below = 0;
        uint32_t above = 0;

        if (!freq_rx_allowed(g, ext))
            g += vfo_step;
        while (below + above < 65534u && g > (below + 1) * vfo_step &&
               freq_rx_allowed(g - (below + 1) * vfo_step, ext))
            below++;
        while (below + above < 65534u &&
               freq_rx_allowed(g + (above + 1) * vfo_step, ext))
            above++;
        lo = g - below * vfo_step;
        hi = g + above * vfo_step;
    }

    vfo_lo = lo;
    total = scan_range_entries(lo, hi, vfo_step);
    /* The first entry above f, the start after the end. */
    if (f >= lo && f < hi && total > 0)
        *first = (uint16_t)(((f - lo) / vfo_step + 1) % total);
    else
        *first = 0;
    return total;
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
        uint16_t e = wrap_from(fsm.next, i);

        freq_t f = entry_freq(e);

        /* Excluded, or out of what the receiver covers: not probed. */
        if (scan_fsm_skipped(&fsm, e) ||
            !freq_rx_allowed(f, state.settings.extendedRx))
            f = 0;
        batch_freq[i] = f;
    }
    batch_first = fsm.next;
    batch_len = n;

    /*
     * Dual watch (Recv): the other side is one more slot of the batch,
     * probed at the speed of the scan. It gets the receiver only when
     * over its threshold (scan_fsm_step).
     */
    batch_w = false;
    if (dual && scan_on_scan_side() &&
        freq_rx_allowed(state.dw_channel.rx_frequency,
                        state.settings.extendedRx))
    {
        batch_freq[n] = state.dw_channel.rx_frequency;
        batch_w = true;
    }
    spectrum_start_list(batch_freq, (uint8_t)(n + (batch_w ? 1 : 0)));
    spectrum_set_list_wide(mem_src);
    batch_sweeps = spectrum_sweeps();
}

static uint16_t scan_pos(void)
{
    uint16_t p = spectrum_scan_pos();

    return (batch_len > 0 && p >= batch_len) ? (uint16_t)(batch_len - 1) : p;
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
    fsm.confirm_ms = confirm_ms(&state.channel);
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

void scan_set_plan(uint8_t plan)
{
    plan_req = (plan < CHPLAN_NUM) ? plan : CHPLAN_OFF;
}

bool scan_start(bool (*valid)(const channel_t *ch), bool *sync_rtx)
{
    uint16_t total;
    uint16_t first;
    uint16_t chan;
    uint8_t  plan;

    if (on)
    {
        plan_req = CHPLAN_OFF;
        return true;
    }
    if (spectrum_is_active())
    {
        plan_req = CHPLAN_OFF;
        return false;
    }

    /*
     * Dual watch: scan the focused side, which takes the receiver. Only
     * Recv shares it with the other side between batches; in Disp the
     * other side is shown, never heard.
     */
    dual = (state.settings.dual_watch == DW_RECV);
    scan_side_b = state.dw_focus_b;
    if (state.settings.dual_watch && state.dw_side_b != scan_side_b)
    {
        dual_watch_swap(sync_rtx);
        *sync_rtx = true;
    }
    valid_ch = valid;
    home = state.channel;
    home_is_mem = state.channel_is_mem;
    home_index = state.channel_index;
    mem_src = home_is_mem;
    plan_src = CHPLAN_OFF;
    plan = plan_req;
    plan_req = CHPLAN_OFF;

    if (mem_src)
    {
        uint16_t pos = 0;

        total = mem_list_build(&mem_list, state.bank_enabled, state.bank,
                               home_index, &pos, keep_for_scan);
        first = (uint16_t)(pos + 1);
    }
    else if (plan != CHPLAN_OFF &&
             chanPlan_fromFreq(plan, home.rx_frequency, &chan) &&
             chanPlan_index(plan, chan, &first))
    {
        /* The plan's channels, from the one after the VFO's */
        plan_src = plan;
        total = chanPlan_count(plan);
        first = (uint16_t)((first + 1) % total);
    }
    else
    {
        range_sel = state.scan_ranges.def;
        total = vfo_list(home.rx_frequency, &first);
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

/*
 * After scan_fsm_start on a new list, from the entry after the start:
 * a scan going down starts from the entry before it instead.
 */
static void keep_direction(bool down)
{
    if (!down)
        return;
    scan_fsm_set_down(&fsm, true);
    fsm.next = scan_fsm_entry(&fsm, fsm.next, 2);
}

bool scan_cycle_range(bool up, char *name, size_t len, bool *sync_rtx)
{
    uint16_t total;
    uint16_t first = 0;
    bool     down;

    if (!on || mem_src || plan_src != CHPLAN_OFF)
        return false;
    spectrum_stop();
    scan_side(sync_rtx);
    go_home();
    down = fsm.down;
    range_sel = scan_ranges_cycle(&state.scan_ranges, range_sel, up);
    total = vfo_list(home.rx_frequency, &first);
    if (scan_fsm_start(&fsm, total, first, resume_ms(),
                       state.settings.scan_carrier != 0,
                       getTick()) != SCAN_ACT_SWEEP)
    {
        scan_stop(false, sync_rtx);
        return false;
    }
    if (dual)
        scan_fsm_set_dual(&fsm, watch_ms(state.dw_channel.mode),
                          dual_watch_hold_ms());
    keep_direction(down);
    floor_known = false;
    start_batch();
    *sync_rtx = true;
    if (name != NULL && len > 0)
    {
        if (range_sel == 0)
        {
            strncpy(name, "None", len - 1);
            name[len - 1] = '\0';
        }
        else
            scan_range_label(&state.scan_ranges.r[range_sel - 1], name, len);
    }
    return true;
}

bool scan_cycle_bank(bool up, char *name, size_t len, bool *sync_rtx)
{
    bankHdr_t hdr;
    uint16_t nbanks = 0;
    uint16_t sel;
    uint16_t pos = 0;
    uint16_t total = 0;
    int slot;
    bool down;

    if (!on || !mem_src)
        return false;
    spectrum_stop();
    scan_side(sync_rtx);
    go_home();

    /* The channel the scan started from, by its number. */
    slot = state.bank_enabled ? mem_bankChannel(state.bank, home_index)
                              : (int)home_index;
    while (nbanks < 255 && mem_bankHeader(&hdr, nbanks) == 0)
        nbanks++;

    /* 0 = all the channels, b + 1 = bank b; banks with nothing skipped. */
    sel = state.bank_enabled ? (uint16_t)(state.bank + 1) : 0;
    for (uint16_t k = 0; k <= nbanks; k++)
    {
        if (up)
            sel = (uint16_t)((sel + 1) % (nbanks + 1));
        else
            sel = (uint16_t)((sel + nbanks) % (nbanks + 1));
        state.bank_enabled = (sel != 0);
        state.bank = (sel != 0) ? (uint16_t)(sel - 1) : 0;
        total = mem_list_build(&mem_list, state.bank_enabled, state.bank,
                               0xffff, NULL, keep_for_scan);
        if (total > 0)
            break;
    }
    if (total == 0)
    {
        scan_stop(false, sync_rtx);
        return false;
    }

    /* Home keeps its channel when it is in the list, else the first. */
    if (!state.bank_enabled)
        home_index = (slot >= 0) ? (uint16_t)slot : 0;
    else
    {
        home_index = 0xffff;
        for (uint16_t i = 0; slot >= 0 && i < 0xffff; i++)
        {
            int c = mem_bankChannel(state.bank, i);

            if (c < 0)
                break;
            if (c == slot)
            {
                home_index = i;
                break;
            }
        }
    }
    total = mem_list_build(&mem_list, state.bank_enabled, state.bank,
                           home_index, &pos, keep_for_scan);
    if (home_index == 0xffff || mem_list_read(&mem_list, pos, &home) != 0 ||
        mem_list.sel[pos] != home_index)
    {
        channel_t ch;

        pos = 0;
        if (mem_list_read(&mem_list, 0, &ch) == 0)
            home = ch;
        home_index = mem_list.sel[0];
    }
    state.channel = home;
    state.channel_index = home_index;

    down = fsm.down;
    if (scan_fsm_start(&fsm, total, (uint16_t)(pos + 1), resume_ms(),
                       state.settings.scan_carrier != 0,
                       getTick()) != SCAN_ACT_SWEEP)
    {
        scan_stop(false, sync_rtx);
        return false;
    }
    if (dual)
        scan_fsm_set_dual(&fsm, watch_ms(state.dw_channel.mode),
                          dual_watch_hold_ms());
    keep_direction(down);
    floor_known = false;
    name_pos = 0xffff;
    start_batch();
    *sync_rtx = true;
    if (name != NULL && len > 0)
    {
        if (!state.bank_enabled || mem_bankHeader(&hdr, state.bank) != 0)
        {
            strncpy(name, "All channels", len - 1);
            name[len - 1] = '\0';
        }
        else
        {
            strncpy(name, hdr.name, len - 1);
            name[len - 1] = '\0';
        }
    }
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
    state.pttDisable = !freq_mode_tx_allowed(state.channel.mode);
    *sync_rtx = true;
}

bool scan_is_on(void)
{
    return on;
}

void scan_direction(bool down, bool *sync_rtx)
{
    if (!on)
        return;
    switch (fsm.phase)
    {
        case SCAN_HOLD:
        case SCAN_CONFIRM:
            /* Leave the channel, the new way. */
            scan_fsm_set_down(&fsm, down);
            fsm.next = scan_fsm_entry(&fsm, fsm.cur, 1);
            act(scan_fsm_next(&fsm, false), sync_rtx);
            break;
        case SCAN_PAUSE:
            scan_fsm_set_down(&fsm, down);
            act(scan_fsm_next(&fsm, false), sync_rtx);
            break;
        case SCAN_SWEEP:
            if (fsm.down == down)
                break;
            {
                /* Turn round where the sweep is. */
                uint16_t e = fsm.watching
                           ? fsm.next
                           : wrap_from(batch_first, scan_pos());

                scan_fsm_set_down(&fsm, down);
                fsm.next = scan_fsm_entry(&fsm, e, 1);
                if (!fsm.watching)
                {
                    spectrum_stop();
                    start_batch();
                }
            }
            break;
        default:
            break;
    }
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
    static int16_t live[SCAN_BATCH + 1];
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
        in.active = dual_watch_rx_active() || carrier_here();
    if (fsm.phase == SCAN_SWEEP && !fsm.watching &&
        spectrum_sweeps() != batch_sweeps)
    {
        spectrum_copy(live, NULL, (uint8_t)(batch_len + (batch_w ? 1 : 0)));
        in.batch_done = true;
        in.batch_len = batch_len;
        batch_thresholds(live, thr);
        if (batch_w)
        {
            int16_t fm = threshold();
            int16_t w_thr = mode_is_dv(state.dw_channel.mode)
                          ? scan_fsm_dv_threshold(fm, floor_known, floor_dbm,
                                                  SCAN_DV_FLOOR_MARGIN_DB,
                                                  SCAN_DV_LOWEST_DBM,
                                                  SCAN_DV_DEFAULT_DBM)
                          : fm;

            in.w_hit = live[batch_len] > w_thr;
        }
        in.hit = scan_fsm_pick_each(&fsm, live, batch_len, batch_first,
                                    thr);
    }
    act(scan_fsm_step(&fsm, &in), sync_rtx);

    /*
     * No TX on a candidate that is not confirmed yet: PTT first brings
     * the radio back home. The RTX sweep already blocks TX.
     */
    {
        bool here = scan_focus_here();
        bool block = here && (fsm.phase == SCAN_CONFIRM);
        bool want = block ||
                    !freq_mode_tx_allowed(dual_watch_focus_channel()->mode);

        if (state.pttDisable != want)
        {
            state.pttDisable = want;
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
    view->down = fsm.down;
    view->plan = plan_src;
    if (!mem_src && plan_src == CHPLAN_OFF)
    {
        view->lo = vfo_lo;
        view->step = vfo_step;
    }
    if (fsm.phase == SCAN_SWEEP && fsm.watching)
        e = fsm.next;
    else if (fsm.phase == SCAN_SWEEP)
        e = wrap_from(batch_first, scan_pos());
    else
        e = fsm.cur;
    view->pos = e;
    view->bar = scan_fsm_bar(&fsm, getTick());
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
