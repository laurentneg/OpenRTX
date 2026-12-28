/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/dual_watch.h"
#include "core/chan_dst.h"
#include "core/fm_tone.h"
#include "core/freq_dir.h"
#include "core/dw_dwell.h"
#include "core/scan.h"
#include "core/utils.h"
#include "core/state.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "rtx/rtx.h"
#ifdef CONFIG_DMR_RX
#include "protocols/DMR/DmrStatus.h"
#endif
#ifdef CONFIG_TETRA
#include "protocols/TETRA/TetraStatus.h"
#endif
#ifdef CONFIG_P25_RX
#include "protocols/P25/P25Status.h"
#endif
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || \
    defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
#define DW_DV
#include "rtx/dv_io.h"
#endif

static bool dw_was_ptt;
/* Tick a call was last heard on the RX side, 0 since the last swap */
static long long dw_heard_at;
/* Tick the RX side's receiver locked to a digital signal, 0 when not */
static long long dw_lock_since;
/* Tick of the last swap: the side's status is read DW_SETTLE_MS later */
static long long dw_arrived_at;
/* The visit of the RX side saw a frame sync */
static bool dw_visit_locked;
/* Noise floor of each side (A, B) and the frequency it belongs to */
static int16_t  dw_floor[2];
static bool     dw_floor_known[2];
static freq_t   dw_floor_freq[2];

/* Readings of a side must cover a frame of its TDMA mobiles */
#define DW_WINDOW_MS         40
#define DW_WINDOW_DMR_MS     70
#define DW_WINDOW_TETRA_MS  120

uint32_t dual_watch_hold_ms(void)
{
    switch (state.settings.dw_hold)
    {
        case DW_HOLD_500MS:
            return 500;
        case DW_HOLD_2S:
            return 2000;
        case DW_HOLD_1S:
        default:
            return 1000;
    }
}

bool dual_watch_rx_active(void)
{
    /*
     * AM and SSB use the same RSSI squelch as FM. Without this, a
     * busy channel never counted as activity and dual watch kept
     * swapping.
     */
    if (state.channel.mode == OPMODE_FM ||
        state.channel.mode == OPMODE_AM ||
        state.channel.mode == OPMODE_USB ||
        state.channel.mode == OPMODE_LSB)
        return rtx_rxSquelchOpen();

#ifdef CONFIG_M17
    if (state.channel.mode == OPMODE_M17)
    {
        /*
         * Valid LSF while in RX indicates useful decode / audio path.
         * Brief LSF without a stream still occupies the side.
         */
        rtxStatus_t st = *rtx_getStatus();
        return st.lsfOk && (st.opStatus == RX);
    }
#endif

#ifdef CONFIG_TETRA
    if (state.channel.mode == OPMODE_TETRA)
    {
        struct tetraStatus ts;
        tetra_getStatus(&ts);
        /* Voice traffic only — cell sync must not pin the dwell. A DMO
         * channel is locked only while someone transmits. */
        return ts.voice || (ts.sync && ts.dmo);
    }
#endif

#ifdef DW_DV
    /*
     * D-STAR, NXDN, dPMR, C4FM: a decoded call (frame lock) holds the
     * side, as TETRA voice does. They had no case here, so dual watch
     * swapped away in the middle of a digital call.
     */
    if (state.channel.mode == OPMODE_DSTAR ||
        state.channel.mode == OPMODE_NXDN ||
        state.channel.mode == OPMODE_DPMR ||
        state.channel.mode == OPMODE_YSF)
        return dv_io_wanted();
#endif
#if defined(CONFIG_DMR_RX)
    /*
     * DMR receives with its own receiver (OpMode_DMR), not dv_link:
     * dv_io_synced() stayed false and scan never stopped on DMR.
     */
    if (state.channel.mode == OPMODE_DMR)
    {
        /*
         * A call the filter takes (colour code, and the talkgroups,
         * RX list or radio ID without Moni TG) is shown on its slot;
         * any other DMR carrier is not activity.
         */
        struct dmrStatus ds;

        dmr_getStatus(&ds);
        return ds.slot[0].active || ds.slot[1].active || ds.slot[2].active;
    }
#elif defined(DW_DV)
    if (state.channel.mode == OPMODE_DMR)
        return dv_io_synced();
#endif
#ifdef CONFIG_P25_RX
    if (state.channel.mode == OPMODE_P25)
        return rtx_rxSquelchOpen();
#endif
#ifdef CONFIG_DVAUTO
    /* Auto: a digital call or FM audio holds the side. */
    if (state.channel.mode == OPMODE_AUTO)
    {
#ifdef CONFIG_M17
        /*
         * An M17 call handed to the M17 receiver: held until the
         * hand-over ends (its link setup comes up to 240 ms late).
         */
        if (rtx_autoM17())
            return true;
#endif
#ifdef CONFIG_P25_RX
        /*
         * As for M17: the P25 receiver settles, then waits for the next
         * frame before it locks, up to 300 ms in which the side was left.
         */
        if (rtx_autoP25())
            return true;
#endif
#ifdef CONFIG_DMR_RX
        /* A DMR call handed to the DMR receiver */
        if (rtx_autoDmr())
        {
            struct dmrStatus ds;

            dmr_getStatus(&ds);
            return ds.locked || ds.slot[0].active || ds.slot[1].active ||
                   ds.slot[2].active;
        }
#endif
        return dv_io_synced();
    }
#endif

    return false;
}

/**
 * The RX side's digital receiver is locked to a signal (frame sync),
 * whether or not a call the channel takes is known yet.
 */
static bool dw_rx_locked(void)
{
#ifdef CONFIG_DMR_RX
    if (state.channel.mode == OPMODE_DMR)
    {
        struct dmrStatus ds;

        dmr_getStatus(&ds);
        return ds.locked;
    }
#endif
#ifdef CONFIG_P25_RX
    if (state.channel.mode == OPMODE_P25)
    {
        struct p25Status ps;

        p25_getStatus(&ps);
        return ps.locked;
    }
#endif
#ifdef DW_DV
    if (state.channel.mode == OPMODE_DSTAR ||
        state.channel.mode == OPMODE_NXDN ||
        state.channel.mode == OPMODE_DPMR ||
        state.channel.mode == OPMODE_YSF
#ifdef CONFIG_DVAUTO
        || state.channel.mode == OPMODE_AUTO
#endif
        )
        return dv_io_synced();
#endif
#ifdef CONFIG_TETRA
    if (state.channel.mode == OPMODE_TETRA)
    {
        struct tetraStatus ts;

        tetra_getStatus(&ts);
        /* A TMO cell as well: then its voice is waited for */
        return ts.sync;
    }
#endif
    return false;
}

/*
 * Modes with a frame sync: dual watch waits for it, then for the call
 * to be named, as the scan does. The others are left as soon as their
 * squelch or header had the time to show.
 */
static bool dw_sync_mode(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_DMR:
        case OPMODE_P25:
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_DPMR:
        case OPMODE_YSF:
        case OPMODE_TETRA:
        case OPMODE_AUTO:
            return true;
        default:
            return false;
    }
}

/* Without a sync: the scan's listening time of the mode. */
static uint32_t dw_listen_ms(const channel_t *ch)
{
    switch (ch->mode)
    {
        case OPMODE_FM:
            if (fm_tone_type(&ch->fm, false) != FM_TONE_OFF)
                return SCAN_CONFIRM_ANALOG_MS + SCAN_CONFIRM_TONE_MS;
            return SCAN_CONFIRM_ANALOG_MS;
        case OPMODE_M17:
            return SCAN_CONFIRM_M17_MS;
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
            return SCAN_CONFIRM_ANALOG_MS;
        default:
            return SCAN_CONFIRM_DV_MS;
    }
}

/* With a sync: the time from the lock to the call named, as the scan. */
static uint32_t dw_confirm_ms(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_TETRA:
            return SCAN_CONFIRM_TETRA_MS;
        case OPMODE_DMR:
            return SCAN_CONFIRM_DMR_MS;
        case OPMODE_P25:
            return SCAN_CONFIRM_P25_MS;
        default:
            return SCAN_CONFIRM_DV_MS;
    }
}

/**
 * Hold dual watch only on real voice / open squelch — not mere sync.
 */
static uint32_t dw_window_ms(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_DMR:
        case OPMODE_AUTO:
            return DW_WINDOW_DMR_MS;
        case OPMODE_TETRA:
            return DW_WINDOW_TETRA_MS;
        default:
            return DW_WINDOW_MS;
    }
}

static bool dw_analog(uint8_t mode)
{
    return mode == OPMODE_FM || mode == OPMODE_AM ||
           mode == OPMODE_USB || mode == OPMODE_LSB;
}

/* Floor of the RX side, forgotten when its frequency changed. */
static uint8_t dw_floor_side(void)
{
    uint8_t s = state.dw_side_b ? 1 : 0;

    if (dw_floor_freq[s] != state.channel.rx_frequency)
    {
        dw_floor_freq[s] = state.channel.rx_frequency;
        dw_floor_known[s] = false;
    }
    return s;
}

/*
 * Signal threshold of the RX side: a few dB over its noise floor. An
 * analog side must also open its squelch.
 */
static int16_t dw_threshold(uint8_t s)
{
    int16_t t = dw_dv_threshold(dw_floor[s], dw_floor_known[s]);

    if (dw_analog(state.channel.mode))
    {
        int16_t sq = (int16_t)(sLevelToRssi(state.settings.sqlLevel) + 1);

        if (sq > t)
            t = sq;
    }
    return t;
}

/* Raw readings of the RX side since the receiver was set on it. */
static uint8_t dw_readings(int16_t *dbm, long long *age)
{
    rssi_t raw[RTX_FRESH_RSSI_MAX];
    long long since;
    uint8_t n = rtx_freshRssi(raw, RTX_FRESH_RSSI_MAX, &since);

    /* Still the side left's: the new configuration is not applied */
    if (since < dw_arrived_at)
        return 0;
    for (uint8_t i = 0; i < n; i++)
        dbm[i] = (int16_t)raw[i];
    *age = getTick() - since;
    return n;
}

/* End of a visit: the side's floor learns from its lowest reading. */
static void dw_visit_end(void)
{
    int16_t dbm[RTX_FRESH_RSSI_MAX];
    long long age = 0;
    uint8_t n = dw_readings(dbm, &age);
    uint8_t s;
    int16_t lowest;

    if (n < DW_CARRIER_MIN_READINGS)
        return;
    lowest = dbm[0];
    for (uint8_t i = 1; i < n; i++)
    {
        if (dbm[i] < lowest)
            lowest = dbm[i];
    }
    s = dw_floor_side();
    dw_floor_update(&dw_floor[s], &dw_floor_known[s], lowest,
                    !dw_visit_locked && dw_heard_at == 0);
}

/* The RX side carries nothing but noise. */
static bool dw_quiet(void)
{
    int16_t dbm[RTX_FRESH_RSSI_MAX];
    long long age = 0;
    uint8_t n = dw_readings(dbm, &age);

    if (n == 0)
        return false;
    return dw_carrier(dbm, n, age, dw_threshold(dw_floor_side()),
                      dw_window_ms(state.channel.mode)) == DW_CARRIER_NONE;
}

static bool dw_has_activity(void)
{
    if (platform_getPttStatus())
        return true;

    return dual_watch_rx_active();
}

/**
 * RTX fields that force a radio reconfigure when the RX side swaps.
 */
static bool dw_rtx_params_differ(const channel_t *a, const channel_t *b)
{
    if (a->mode != b->mode ||
        a->bandwidth != b->bandwidth ||
        a->rx_frequency != b->rx_frequency ||
        a->tx_frequency != b->tx_frequency ||
        a->power != b->power)
        return true;

    if (a->mode == OPMODE_FM && !fm_tone_same(&a->fm, &b->fm))
        return true;

#ifdef CONFIG_TETRA
    if (a->mode == OPMODE_TETRA &&
        (a->tetra.issi != b->tetra.issi ||
         a->tetra.list_index != b->tetra.list_index ||
         a->tetra.listen_all != b->tetra.listen_all ||
         chan_dst_tetraGssi(a) != chan_dst_tetraGssi(b)))
        return true;
#endif

    return false;
}

channel_t *dual_watch_focus_channel(void)
{
    if (!state.settings.dual_watch)
        return &state.channel;

    /* Focus A/B maps through the RX swap of channel <-> dw_channel. */
    if (state.dw_focus_b == state.dw_side_b)
        return &state.channel;
    return &state.dw_channel;
}

void dual_watch_get_ab(channel_t **ch_a, channel_t **ch_b)
{
    if (ch_a == NULL || ch_b == NULL)
        return;

    if (state.dw_side_b)
    {
        *ch_b = &state.channel;
        *ch_a = &state.dw_channel;
    }
    else
    {
        *ch_a = &state.channel;
        *ch_b = &state.dw_channel;
    }
}

void dual_watch_toggle_focus(void)
{
    state.dw_focus_b = !state.dw_focus_b;
}

void dual_watch_note_activity(void)
{
    state.dw_last_activity = getTick();
}

void dual_watch_swap(bool *sync_rtx)
{
    if (sync_rtx == NULL)
        return;

    dw_visit_end();

    channel_t tmp = state.channel;
    /* Same channel on A and B, one of them in reverse or mono: differs */
    bool need_sync = dw_rtx_params_differ(&state.channel, &state.dw_channel) ||
                     freq_dir_get(false) != freq_dir_get(true);

    state.channel = state.dw_channel;
    state.dw_channel = tmp;

    /* Memory index, bank and VFO snapshot follow their channel. */
    channel_t vfo_tmp = state.vfo_channel;
    uint16_t index_tmp = state.channel_index;
    bool mem_tmp = state.channel_is_mem;
    bool bank_en_tmp = state.bank_enabled;
    uint16_t bank_tmp = state.bank;

    state.vfo_channel = state.dw_vfo_channel;
    state.dw_vfo_channel = vfo_tmp;
    state.channel_index = state.dw_channel_index;
    state.dw_channel_index = index_tmp;
    state.channel_is_mem = state.dw_is_mem;
    state.dw_is_mem = mem_tmp;
    state.bank_enabled = state.dw_bank_enabled;
    state.dw_bank_enabled = bank_en_tmp;
    state.bank = state.dw_bank;
    state.dw_bank = bank_tmp;
    state.dw_side_b = !state.dw_side_b;
    state.dw_last_activity = getTick();
    dw_arrived_at = state.dw_last_activity;
    dw_lock_since = 0;
    dw_heard_at = 0;
    dw_visit_locked = false;

    /*
     * Identical A/B VFOs must not thrash rtx_configure every dwell —
     * that flooded the Linux emulator and stalled the UI loop.
     */
    if (need_sync)
        *sync_rtx = true;
}

uint8_t dual_watch_next_mode(uint8_t mode, int dir)
{
    static const uint8_t order[] = { DW_OFF, DW_DISP, DW_RECV };
    unsigned i;

    for (i = 0; i < sizeof(order) && order[i] != mode; i++)
        ;
    if (i >= sizeof(order))
        i = 0;
    i = (i + sizeof(order) + (dir < 0 ? -1 : 1)) % sizeof(order);
    return order[i];
}

__attribute__((weak)) bool dual_watch_paused(void)
{
    return false;
}

void dual_watch_task(bool *sync_rtx)
{
    if (sync_rtx == NULL)
        return;

    if (!state.settings.dual_watch)
    {
        dw_was_ptt = false;
        return;
    }

    bool ptt = platform_getPttStatus();

    /*
     * TX always uses the focus VFO. If focus != RX side, force an RTX
     * reconfigure on PTT press/release so freqs/mode match.
     */
    if (ptt != dw_was_ptt && (state.dw_focus_b != state.dw_side_b))
        *sync_rtx = true;
    dw_was_ptt = ptt;

    if (ptt)
    {
        dual_watch_note_activity();
        return;
    }

    /*
     * Editing (quick menu, menus, editors): the receiver goes to the
     * edited VFO and stays there, so what is shown and changed is the
     * VFO heard, and no swap moves it under the user's keys. Dual
     * standby (Disp) always works this way: only the focus VFO hears.
     */
    if (state.settings.dual_watch == DW_DISP || dual_watch_paused())
    {
        /*
         * A call heard on the other VFO when a menu opens is not cut:
         * the receiver stays on it until the call ends and its hold time
         * is over, then goes to the edited VFO. In Disp only the focus
         * VFO hears, the other one is left at once.
         */
        if (state.settings.dual_watch != DW_DISP &&
            state.dw_focus_b != state.dw_side_b)
        {
            long long now = getTick();

            if (dw_has_activity())
                dw_heard_at = now;
            if (dw_heard_at != 0 &&
                (now - dw_heard_at) < (long long)dual_watch_hold_ms())
                return;
        }
        if (state.dw_focus_b != state.dw_side_b)
            dual_watch_swap(sync_rtx);
        dual_watch_note_activity();
        return;
    }

    long long now = getTick();
    bool settled = (now - dw_arrived_at) >= DW_SETTLE_MS;

    /* Just after a swap the status may still be the side left's. */
    if (settled && dw_has_activity())
    {
        dw_heard_at = now;
        dual_watch_note_activity();
        dw_lock_since = 0;
        return;
    }

    bool sync_mode = dw_sync_mode(state.channel.mode);

    if (settled && sync_mode && dw_rx_locked())
    {
        if (dw_lock_since == 0)
            dw_lock_since = now;
        dw_visit_locked = true;
    }
    else
        dw_lock_since = 0;

    dwDwell_t d = {
        .now        = now,
        .arrived    = dw_arrived_at,
        .heard      = dw_heard_at,
        .lock_since = dw_lock_since,
        .sync_mode  = sync_mode,
        .listen_ms  = dw_listen_ms(&state.channel),
        .confirm_ms = dw_confirm_ms(state.channel.mode),
        .timeout_ms = dual_watch_hold_ms(),
        .quiet      = dw_lock_since == 0 && dw_quiet(),
    };

    if (dw_dwell_leave(&d))
        dual_watch_swap(sync_rtx);
}
