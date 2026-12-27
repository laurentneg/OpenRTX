/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/roam.h"
#include "core/roam_chan.h"
#include "core/roam_fsm.h"
#include "core/dual_watch.h"
#include "core/freq_limits.h"
#include "core/mem_list.h"
#include "core/scan.h"
#include "core/scan_banks.h"
#include "core/spectrum.h"
#include "core/state.h"
#include "interfaces/cps_io.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "rtx/rtx.h"
#include <string.h>
#ifdef CONFIG_DMR_RX
#include "protocols/DMR/DmrStatus.h"
#endif
#ifdef CONFIG_TETRA
#include "protocols/TETRA/TetraStatus.h"
#endif
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || \
    defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
#define ROAM_DV
#include "rtx/dv_io.h"
#endif

/*
 * The probe reads every channel of the bank with the spectrum's table
 * sweep (RSSI only, in the RTX thread), as the scan does, twice, and
 * takes the mean. The receiver is off the channel for that time, about
 * 2 x 10 ms a channel, and its demodulator starts again after.
 */
#define ROAM_MAX        32
#define ROAM_SWEEPS     2
#define ROAM_PROBE_MS   3000    /* a probe that takes longer is left */
#define ROAM_SYNC_MS    100     /* sync state read every 100 ms */

#define ROAM_SIDE_MS    500     /* receiver settling on a side heard */

/*
 * One roaming per VFO: in dual watch (Recv) the receiver alternates
 * between A and B, each side may be on a channel of its own roaming
 * bank, and each roams over its own list while it is the side heard.
 * Indexed by the A/B side state.channel is on (state.dw_side_b).
 */
typedef struct
{
    roamFsm_t fsm;
    bool      active;           /* a roaming bank on the channel */

    /* What roaming started from: a change of any of them starts again. */
    uint8_t   ctx_slot;
    bool      ctx_bank_enabled;
    uint16_t  ctx_bank;
    uint16_t  ctx_ch;
    uint8_t   ctx_flags;
    bool      ctx_chan;         /* a roaming channel, not a bank's */
    freq_t    site_freq;        /* where a roaming channel was left */

    uint8_t   n_ch;
    uint16_t  ch_num[ROAM_MAX];
    freq_t    ch_freq[ROAM_MAX];

    bool      was_synced;
    long long sync_tick;
    uint32_t  ext_seen;
}
roamSide_t;

static roamSide_t sides[2] = {
    { .ctx_slot = SCAN_BANK_MAX, .ctx_ch = 0xffff },
    { .ctx_slot = SCAN_BANK_MAX, .ctx_ch = 0xffff },
};
static roamSide_t *rs = &sides[0];  /* the side heard now */
static uint8_t   rs_side;
static long long side_since;        /* tick the receiver came on it */

static bool      probing;
static uint8_t   probe_side;
static uint32_t  probe_owner;   /* spectrum_starts() of the probe */
static uint32_t  probe_sweeps;
static long long probe_t0;
static int32_t   acc[ROAM_MAX];
static uint8_t   acc_n;

static volatile uint32_t ext_losses;

void roam_note_sync_lost(void)
{
    ext_losses++;
}

bool roam_is_on(void)
{
    return rs->active && rs->n_ch >= 2;
}

bool roam_side_is_on(bool side_b)
{
    const roamSide_t *r = &sides[side_b ? 1 : 0];

    return r->active && r->n_ch >= 2;
}

bool roam_is_probing(void)
{
    return probing;
}

/*
 * Channel number of the memory tuned, -1 when none. In a bank it takes
 * reads of the codeplug: kept until the selection changes, or a menu
 * (where the banks and channels are edited) is opened.
 */
static bool     k_valid;
static uint16_t k_bank;
static uint16_t k_index;
static int      k_ch;

static int current_channel(void)
{
    if (!state.channel_is_mem)
        return -1;
    if (!state.bank_enabled)
        return (int)state.channel_index;
    if (!k_valid || k_bank != state.bank || k_index != state.channel_index)
    {
        k_ch = mem_bankChannel(state.bank, state.channel_index);
        k_valid = true;
        k_bank = state.bank;
        k_index = state.channel_index;
    }
    return k_ch;
}

/* Selection index of channel ch, as the UI loads it. */
static int selection_of(uint16_t ch)
{
    if (!state.bank_enabled)
        return (int)ch;
    for (uint16_t pos = 0; pos < SCAN_BANK_CHANNELS; pos++)
    {
        int c = mem_bankChannel(state.bank, pos);

        if (c < 0)
            break;
        if (c == (int)ch)
            return (int)pos;
    }
    return -1;
}

/*
 * Channels of the bank, in their order; cur receives the tuned one, by
 * its number, or for a roaming channel rc by its frequency.
 */
static uint8_t build_list(uint8_t slot, uint16_t tuned,
                          const channel_t *rc, freq_t at, uint8_t *cur)
{
    const scanBank_t *b = &state.scan_banks.b[slot];
    channel_t c;
    uint8_t n = 0;

    *cur = 0;
    for (uint16_t i = 0; i < SCAN_BANK_CHANNELS && n < ROAM_MAX; i++)
    {
        if (!scan_bank_has(b, i) || cps_readChannel(&c, i) != 0)
            continue;
        if (!freq_rx_allowed(c.rx_frequency, state.settings.extendedRx))
            continue;
        if ((rc != NULL) ? !roam_chan_site(rc, &c) : roam_chan_is(&c))
            continue;
        if ((rc != NULL) ? (c.rx_frequency == at) : (i == tuned))
            *cur = n;
        rs->ch_num[n] = i;
        rs->ch_freq[n] = c.rx_frequency;
        n++;
    }
    return n;
}

static void probe_end(bool *sync_rtx)
{
    /* The sweep may have been taken over (spectrum screen): leave it. */
    if (spectrum_is_active() && spectrum_starts() == probe_owner)
    {
        spectrum_stop();
        *sync_rtx = true;
    }
    probing = false;
}

static void leave_side(roamSide_t *r, bool *sync_rtx)
{
    if (probing && &sides[probe_side] == r)
        probe_end(sync_rtx);
    if (r->active)
        roam_fsm_stop(&r->fsm);
    /* The context stays: coming back to it is not a new bank. */
    r->active = false;
    r->n_ch = 0;
}

static void leave(bool *sync_rtx)
{
    leave_side(&sides[0], sync_rtx);
    leave_side(&sides[1], sync_rtx);
    k_valid = false;
}

/* Sync state of the receiver, false when it has none to read. */
static bool synced_now(void)
{
    switch (state.channel.mode)
    {
#ifdef CONFIG_DMR_RX
        case OPMODE_DMR:
        {
            struct dmrStatus ds;

            dmr_getStatus(&ds);
            return ds.locked;
        }
#endif
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
        {
            struct tetraStatus ts;

            tetra_getStatus(&ts);
            return ts.sync;
        }
#endif
#ifdef ROAM_DV
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_DPMR:
        case OPMODE_YSF:
#ifndef CONFIG_DMR_RX
        case OPMODE_DMR:
#endif
            return dv_io_synced();
#endif
        default:
            return false;
    }
}

static uint8_t sync_losses(long long now)
{
    uint32_t ext = ext_losses;
    uint8_t k = 0;

    if (ext != rs->ext_seen)
    {
        uint32_t d = ext - rs->ext_seen;

        k = (d > ROAM_LOSS_MAX) ? ROAM_LOSS_MAX : (uint8_t)d;
        rs->ext_seen = ext;
    }
    if (now - rs->sync_tick >= ROAM_SYNC_MS)
    {
        bool s = synced_now();

        rs->sync_tick = now;
        if (rs->was_synced && !s)
            k++;
        rs->was_synced = s;
    }
    return k;
}

bool roam_first_site(channel_t *ch)
{
    uint8_t slot = roam_chan_slot(ch);
    channel_t c;

    if (slot >= SCAN_BANK_MAX)
        return false;
    for (uint16_t i = 0; i < SCAN_BANK_CHANNELS; i++)
    {
        if (!scan_bank_has(&state.scan_banks.b[slot], i) ||
            cps_readChannel(&c, i) != 0 || !roam_chan_site(ch, &c))
            continue;
        roam_chan_take(ch, &c);
        return true;
    }
    return false;
}

static void tune(uint8_t idx, bool *sync_rtx)
{
    channel_t c;
    int sel;

    if (rs->ctx_chan)
    {
        /* A roaming channel stays selected: only its site changes. */
        if (cps_readChannel(&c, rs->ch_num[idx]) != 0)
            return;
        roam_chan_take(&state.channel, &c);
        rs->site_freq = c.rx_frequency;
        rs->was_synced = false;
        *sync_rtx = true;
        return;
    }
    sel = selection_of(rs->ch_num[idx]);
    if (sel < 0 || cps_readChannel(&c, rs->ch_num[idx]) != 0)
        return;
    state.channel = c;
    state.channel_is_mem = true;
    state.channel_index = (uint16_t)sel;
    state.pttDisable = !freq_mode_tx_allowed(c.mode);
    rs->ctx_ch = rs->ch_num[idx];
    rs->was_synced = false;
    *sync_rtx = true;
}

static void probe_start(void)
{
    spectrum_start_list(rs->ch_freq, rs->n_ch);
    probe_side = rs_side;
    probe_owner = spectrum_starts();
    probe_sweeps = spectrum_sweeps();
    probe_t0 = getTick();
    memset(acc, 0, sizeof(acc));
    acc_n = 0;
    probing = true;
}

static void probe_poll(long long now, bool *sync_rtx)
{
    uint32_t s = spectrum_sweeps();

    if (!spectrum_is_active() || spectrum_starts() != probe_owner)
    {
        /* Someone else stopped or took the sweep. */
        probing = false;
        roam_fsm_abort(&rs->fsm, now);
        *sync_rtx = true;
        return;
    }
    if (now - probe_t0 > ROAM_PROBE_MS)
    {
        probe_end(sync_rtx);
        roam_fsm_abort(&rs->fsm, now);
        return;
    }
    if (s == probe_sweeps)
        return;
    probe_sweeps = s;
    {
        int16_t live[ROAM_MAX];

        spectrum_copy(live, NULL, rs->n_ch);
        for (uint8_t i = 0; i < rs->n_ch; i++)
            acc[i] += live[i];
    }
    if (++acc_n < ROAM_SWEEPS)
        return;

    {
        int16_t dbm[ROAM_MAX];
        uint8_t was = rs->fsm.cur;
        uint8_t to;

        for (uint8_t i = 0; i < rs->n_ch; i++)
            dbm[i] = (int16_t)(acc[i] / ROAM_SWEEPS);
        probe_end(sync_rtx);
        to = roam_fsm_pick(&rs->fsm, dbm, now);
        if (to != was)
            tune(to, sync_rtx);
    }
}

void roam_task(bool *sync_rtx)
{
    long long now = getTick();
    uint8_t sel_slot = SCAN_BANK_MAX;
    uint8_t side = state.dw_side_b ? 1 : 0;
    uint8_t slot;
    bool chan;
    int ch;

    /* Others own the receiver: scan, spectrum, menus. */
    if (scan_is_on() || (!probing && spectrum_is_active()) ||
        dual_watch_paused())
    {
        leave(sync_rtx);
        return;
    }

    /* Single watch: only the side heard roams. */
    if (state.settings.dual_watch == DW_OFF)
        leave_side(&sides[side ^ 1], sync_rtx);

    /*
     * Dual watch moved the receiver to the other side (A/B): its own
     * roaming goes on there. A probe of the side left is given up, and
     * the receiver settles before its signal and sync are judged.
     */
    if (side != rs_side)
    {
        if (probing && probe_side != side)
        {
            probe_end(sync_rtx);
            roam_fsm_abort(&rs->fsm, now);
        }
        rs_side = side;
        rs = &sides[side];
        side_since = now;
        rs->was_synced = false;
        rs->ext_seen = ext_losses;
    }

    ch = current_channel();
    if (state.bank_enabled)
        sel_slot = scan_banks_slot_at(&state.scan_banks,
                                      (uint8_t)state.bank);
    slot = (ch >= 0) ? scan_banks_roam_slot(&state.scan_banks, (uint16_t)ch,
                                            state.bank_enabled
                                            ? sel_slot : SCAN_BANK_MAX)
                     : SCAN_BANK_MAX;
    /* A roaming channel follows its own bank, whatever is selected. */
    chan = (ch >= 0) && roam_chan_is(&state.channel);
    if (chan)
    {
        slot = roam_chan_slot(&state.channel);
        if (!state.scan_banks.b[slot].used)
            slot = SCAN_BANK_MAX;
    }
    if (slot >= SCAN_BANK_MAX)
    {
        leave_side(rs, sync_rtx);
        return;
    }

    /* A new bank, a channel picked by hand, the bank edited: start. */
    if (!rs->active || slot != rs->ctx_slot || (uint16_t)ch != rs->ctx_ch ||
        state.bank_enabled != rs->ctx_bank_enabled ||
        state.bank != rs->ctx_bank || chan != rs->ctx_chan ||
        state.scan_banks.b[slot].flags != rs->ctx_flags)
    {
        /* A bank just selected takes its strongest, not over a call. */
        bool launched = state.bank_enabled &&
                        (!rs->ctx_bank_enabled || state.bank != rs->ctx_bank ||
                         slot != rs->ctx_slot) &&
                        !platform_getPttStatus() && !dual_watch_rx_active();
        roamCfg_t cfg;
        uint8_t cur;
        freq_t at = state.channel.rx_frequency;

        if (chan)
        {
            bool again = rs->ctx_chan && (uint16_t)ch == rs->ctx_ch &&
                         slot == rs->ctx_slot;

            /* Back from a menu: on the site it was left on. */
            if (again && rs->site_freq != 0)
                at = rs->site_freq;
            launched = !again && !platform_getPttStatus() &&
                       !dual_watch_rx_active();
        }

        if (probing)
            probe_end(sync_rtx);
        roam_fsm_defaults(&cfg);
        cfg.check_ms = scan_bank_roam_ms(
                           scan_bank_roam(&state.scan_banks.b[slot]));
        /* Roaming off on the bank: the default, for this channel only */
        if (cfg.check_ms == 0)
            cfg.check_ms = scan_bank_roam_ms(1);
        cfg.weak_dbm = scan_bank_weak_dbm(
                           scan_bank_weak(&state.scan_banks.b[slot]));
        rs->n_ch = build_list(slot, (uint16_t)ch,
                              chan ? &state.channel : NULL, at, &cur);
        rs->ctx_chan = chan;
        rs->site_freq = 0;
        rs->ctx_slot = slot;
        rs->ctx_ch = (uint16_t)ch;
        rs->ctx_bank_enabled = state.bank_enabled;
        rs->ctx_bank = state.bank;
        rs->ctx_flags = state.scan_banks.b[slot].flags;
        rs->active = true;
        rs->was_synced = false;
        rs->ext_seen = ext_losses;
        if (roam_fsm_start(&rs->fsm, &cfg, rs->n_ch, cur, launched, now) ==
            ROAM_ACT_PROBE)
            probe_start();
        return;
    }

    /*
     * The channel was loaded again (edited, or picked in the list): back
     * from the frequency stored with it to its site.
     */
    if (chan && !probing && rs->n_ch != 0 && !platform_getPttStatus())
    {
        if (state.channel.rx_frequency != rs->ch_freq[rs->fsm.cur])
            tune(rs->fsm.cur, sync_rtx);
        rs->site_freq = state.channel.rx_frequency;
    }

    if (rs->n_ch < 2)
        return;

    if (probing)
    {
        roamInput_t in;

        memset(&in, 0, sizeof(in));
        in.now = now;
        in.ptt = platform_getPttStatus();
        if (roam_fsm_step(&rs->fsm, &in) == ROAM_ACT_ABORT)
        {
            probe_end(sync_rtx);
            return;
        }
        probe_poll(now, sync_rtx);
        return;
    }

    /* Just back on this side: RSSI and sync still those of the other. */
    if (now - side_since < ROAM_SIDE_MS)
    {
        rs->ext_seen = ext_losses;
        return;
    }

    {
        roamInput_t in;

        in.now = now;
        in.ptt = platform_getPttStatus();
        in.voice = dual_watch_rx_active();
        in.rssi = (int16_t)rtx_getRssi();
        in.losses = sync_losses(now);
        if (roam_fsm_step(&rs->fsm, &in) == ROAM_ACT_PROBE)
            probe_start();
    }
}
