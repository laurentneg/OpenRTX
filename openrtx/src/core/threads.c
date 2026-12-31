/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan.h"
#include "core/chan_dst.h"
#include "core/roam.h"
#include "hwconfig.h"
#include <pthread.h>
#include "core/ui.h"
#include "core/state.h"
#include "core/threads.h"
#include "core/graphics.h"
#include "interfaces/platform.h"
#include "interfaces/delays.h"
#include "interfaces/radio.h"
#include "core/event.h"
#include "rtx/rtx.h"
#include <stdlib.h>
#include <string.h>
#include "core/utils.h"
#include "core/input.h"
#include "core/backup.h"
#include "core/gps.h"
#include "core/voicePrompts.h"
#include "core/dual_watch.h"
#include "core/freq_dir.h"
#include "core/fm_tone.h"
#include "core/spectrum.h"
#include "core/mic_gain.h"
#include "core/mic_noise.h"
#include "core/freq_limits.h"
#include "core/identity.h"
#ifdef CONFIG_APPS
#include "core/app_host.h"
#endif
#ifdef CONFIG_DVAUTO
#include "rtx/dv_auto.h"
#endif
#include "core/messages.h"
#include "protocols/M17/MessageSource.h"
#include "core/beeps.h"

#if defined(PLATFORM_TTWRPLUS)
#include "pmu.h"
#endif

#if defined(PLATFORM_C62)
#include <stdio.h>
/* UI loop held up longer than this (normally 25 ms): logged */
#define UI_STALL_LOG_MS 70
#endif

#ifdef PLATFORM_LINUX
#include <stdio.h>
#include <stdlib.h>

/**
 * Linux gives threads megabytes of stack, so a radio overflow stays
 * invisible. Paint the C62 budget below this frame and measure it.
 */
typedef struct
{
    const char *name;
    size_t limit;
    uint8_t *base;
    uint8_t *mark;
    uint8_t *paint_end;
    bool warned;
} stack_guard_t;

static uint8_t *stack_ptr(void)
{
    return __builtin_frame_address(0);
}

static void stack_guard_fail(const stack_guard_t *g, size_t used)
{
    fprintf(stderr,
            "openrtx: %s thread used %zu of %zu stack bytes.\n"
            "The radio gives this thread the same budget and "
            "would stay on the OpenRTX splash.\n",
            g->name, used, g->limit);
    fflush(stderr);
    abort();
}

static void stack_guard_arm(stack_guard_t *g, const char *name,
                            size_t limit, void *frame)
{
    uint8_t *base = frame;
    uint8_t *sp = stack_ptr();
    size_t live;

    memset(g, 0, sizeof(*g));
    g->name = name;
    g->limit = limit;
    g->base = base;

    if (frame == NULL || sp >= base || limit < 512)
        return;

    live = (size_t)(base - sp);
    if (live >= limit)
        stack_guard_fail(g, live);

    g->mark = base - limit;
    /* Leave the live frame and the x86 red zone unpainted. */
    g->paint_end = sp - 128;
    if (g->paint_end <= g->mark)
        return;

    memset(g->mark, 0xA5, (size_t)(g->paint_end - g->mark));
}

static size_t stack_guard_used(const stack_guard_t *g)
{
    uint8_t *p = g->mark;

    if (p == NULL)
        return 0;

    while (p < g->paint_end && *p == 0xA5)
        p++;

    return (size_t)(g->base - p);
}

static void stack_guard_check(stack_guard_t *g)
{
    size_t used;

    if (g->mark == NULL)
        return;

    used = stack_guard_used(g);
    if (used >= g->limit)
        stack_guard_fail(g, used);

    /* Four fifths of the radio budget: warn once, before it faults. */
    if (!g->warned && used * 5 >= g->limit * 4)
    {
        fprintf(stderr,
                "openrtx: %s thread used %zu of %zu stack bytes.\n",
                g->name, used, g->limit);
        fflush(stderr);
        g->warned = true;
    }
}

static void thread_create(pthread_t *id, pthread_attr_t *attr,
                          void *(*fn)(void *), const char *name)
{
    int err = pthread_create(id, attr, fn, NULL);

    if (err != 0)
    {
        fprintf(stderr, "openrtx: cannot start %s thread: %s\n",
                name, strerror(err));
        abort();
    }
}
#endif

/* Mutex for concurrent access to RTX state variable */
pthread_mutex_t rtx_mutex;

#ifdef CONFIG_TETRA
/* Off the UI stack: these copies are only used by ui_threadFunc. */
static tetraGroup_t ui_grp_snap[TETRA_GROUP_MAX];
static tetraGroupList_t ui_list_snap[TETRA_LIST_MAX];
#endif

/**
 * \internal Thread managing user input and UI
 */
void *ui_threadFunc(void *arg)
{
    (void) arg;

#ifdef PLATFORM_LINUX
    stack_guard_t stack_guard;

    stack_guard_arm(&stack_guard, "UI", UI_THREAD_STKSIZE,
                    __builtin_frame_address(0));
#endif

    kbd_msg_t   kbd_msg;
    rtxStatus_t rtx_cfg = { 0 };
    bool        sync_rtx = true;
    long long   time     = 0;

    #if defined(CONFIG_MESSAGES)
    messages_init();
    #endif

    #if defined(CONFIG_M17_SMS)
    messages_registerSource(&m17_sms_src);
    #endif

    // Load initial state and update the UI
    ui_saveState();
    ui_updateGUI();
#ifdef PLATFORM_LINUX
    /* This draw is the one that used to fault the radio before the splash. */
    stack_guard_check(&stack_guard);
#endif

    // Keep the splash screen for one second  before rendering the new UI screen
    sleepFor(1u, 0u);
    gfx_render();

#if defined(PLATFORM_C62)
    long long ui_last = getTick();
#endif

    while(state.devStatus != SHUTDOWN)
    {
        time = getTick();

#if defined(PLATFORM_C62)
        /*
         * The keyboard is read here, every 25 ms: a key pressed and let go
         * while this loop is held up is lost. Log the holds to find them.
         */
        if (time - ui_last >= UI_STALL_LOG_MS)
            printf("ui: held %lld ms\n", time - ui_last);
        ui_last = time;
#endif

        if(input_scanKeyboard(&kbd_msg))
        {
            ui_pushEvent(EVENT_KBD, kbd_msg.value);
        }

        pthread_mutex_lock(&state_mutex);   // Lock r/w access to radio state
        ui_updateFSM(&sync_rtx);            // Update UI FSM
        /* Reverse and mono end with the channel they were set on. */
        if (freq_dir_track(state.dw_side_b, &state.channel,
                           state.channel_is_mem ? (int) state.channel_index
                                                : FREQ_DIR_VFO))
            sync_rtx = true;
        freq_dir_track(!state.dw_side_b, &state.dw_channel,
                       state.dw_is_mem ? (int) state.dw_channel_index
                                       : FREQ_DIR_VFO);
        ui_saveState();                     // Save local state copy
        pthread_mutex_unlock(&state_mutex); // Unlock r/w access to radio state

        vp_tick();                           // continue playing voice prompts in progress if any.

#ifdef C62_REMOTE
        // The remote control changed the channel
        extern volatile bool ui_rtxSyncRequest;
        if(ui_rtxSyncRequest)
        {
            ui_rtxSyncRequest = false;
            sync_rtx = true;
        }
#endif
        #if defined(CONFIG_MESSAGES)
        if(messages_task(state.channel.mode) > 0)
            vp_beep(BEEP_NEW_MESSAGE, LONG_BEEP);
        #endif

#ifdef CONFIG_DVAUTO
        /* Auto mode switches to the mode heard for the time of a PTT. */
        {
            static bool auto_was_ptt;
            bool ptt = platform_getPttStatus();

            if (ptt != auto_was_ptt &&
                (state.channel.mode == OPMODE_AUTO ||
                 state.dw_channel.mode == OPMODE_AUTO))
                sync_rtx = true;
            auto_was_ptt = ptt;
        }
#endif

        /*
         * Dual watch with the focus on the side not received: on a PTT
         * press or release the configuration switches between the two
         * sides at once, in this loop, whatever the dual watch task or a
         * scan does after.
         */
        {
            static bool dw_ptt_was;
            bool ptt = platform_getPttStatus();

            if (ptt != dw_ptt_was && state.settings.dual_watch &&
                state.dw_focus_b != state.dw_side_b)
                sync_rtx = true;
            dw_ptt_was = ptt;
        }

        // If synchronization needed take mutex and update RTX configuration
        if(sync_rtx)
        {
            channel_t ch_snap;
            settings_t set_snap;
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
            dvConfig_t dv_snap;
#endif
#ifdef CONFIG_DMR
            uint32_t dmr_tg[DMR_CONTACT_MAX];
            uint8_t dmr_ntg;
            uint8_t dmr_moni;
#endif
            bool tone_en;
            bool tx_disable;
            bool ptt_disable;
            char src_snap[9];
            bool snap_mem;
            bool rx_only_side;
            uint8_t snap_identity;
            uint8_t app_mode;
            int32_t app_offset;
            pthread_mutex_lock(&state_mutex);
            app_mode   = state.app_opmode;
            app_offset = state.app_rx_offset;
            bool dw_other = state.settings.dual_watch &&
                            (state.dw_focus_b != state.dw_side_b);
            bool ptt_snap = platform_getPttStatus();
            /*
             * RX uses the current DW RX side (state.channel). TX uses the
             * edit-focus VFO when dual watch is on and focus differs.
             * Without PTT that configuration is the other side's, for RX
             * only: the RTX thread reads PTT on its own and would key up
             * with it before the focus side's configuration arrives, on
             * the wrong frequency, or not at all when that frequency is
             * out of the TX bands (PA refused, the mode left in TX).
             */
            rx_only_side = dw_other && !ptt_snap;
            if (dw_other && ptt_snap)
            {
                ch_snap = state.dw_channel;
                snap_mem = state.dw_is_mem;
                freq_dir_apply(!state.dw_side_b, &ch_snap,
                               snap_mem ? (int) state.dw_channel_index
                                        : FREQ_DIR_VFO);
            }
            else
            {
                ch_snap = state.channel;
                snap_mem = state.channel_is_mem;
                freq_dir_apply(state.dw_side_b, &ch_snap,
                               snap_mem ? (int) state.channel_index
                                        : FREQ_DIR_VFO);
            }
            /*
             * Own callsign and IDs: a memory channel's identity, the
             * default identity (the star) on a VFO, in every mode.
             */
            snap_identity = snap_mem ? ch_snap.identity : 0;
            (void) snap_identity;
#ifdef CONFIG_DVAUTO
            /*
             * Auto mode answers in the mode it heard, with what it
             * heard (slot, talkgroup, repeaters...). Nothing heard on
             * this frequency: no transmission.
             */
            if (ch_snap.mode == OPMODE_AUTO && platform_getPttStatus())
                dv_link_auto_apply(&ch_snap);
#endif
            set_snap = state.settings;
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
            dv_snap = state.dv;
            dv_snap.nxdn_ran = ch_snap.nxdn_ran;
            /* NXDN leaves it 0; DMR keeps its colour code and call type there */
            dv_snap.nxdn_96 = ch_snap.nxdn_96;
            dv_snap.nxdn_src = ch_snap.nxdn_src;
            dv_snap.nxdn_dst = ch_snap.nxdn_dst;
            dv_snap.ysf_rx_dgid = ch_snap.ysf_rx_dgid;
            dv_snap.ysf_tx_dgid = ch_snap.ysf_tx_dgid;
            dv_snap.ysf_narrow = ch_snap.ysf_narrow;
            dv_snap.ysf_dt = ch_snap.ysf_dt;
            memcpy(dv_snap.ysf_dest, ch_snap.ysf_dest, 10);
            memcpy(dv_snap.dstar_ur, ch_snap.dstar_ur, 8);
            memcpy(dv_snap.dstar_rpt1, ch_snap.dstar_rpt1, 8);
            memcpy(dv_snap.dstar_rpt2, ch_snap.dstar_rpt2, 8);
            dv_snap.dpmr_own = ch_snap.dpmr_own;
            dv_snap.dpmr_called = ch_snap.dpmr_called;
#ifdef CONFIG_DMR
            /* DMR calls from the radio ID, not from the channel. */
            if (ch_snap.mode == OPMODE_DMR)
                dv_snap.dpmr_own = state.dmr.my_id;
#ifdef CONFIG_P25_RX
            /* P25 too: unit IDs are 24 bits, as DMR's */
            if (ch_snap.mode == OPMODE_P25)
                dv_snap.dpmr_own = state.dmr.my_id;
#endif
            dmr_ntg = 0;
            dmr_moni = (uint8_t) ((state.dmr.moni_cc ? 1u : 0u) |
                                  (state.dmr.moni_tg ? 2u : 0u));
            /* Channel TG first, then the talkgroups of its RX list. */
            if ((ch_snap.nxdn_96 & 0x90u) != 0x90u &&
                ch_snap.dpmr_called != 0)
                dmr_tg[dmr_ntg++] = ch_snap.dpmr_called & DMR_ID_MAX;
            if (ch_snap.nxdn_ran >= 1 && ch_snap.nxdn_ran <= DMR_LIST_MAX)
            {
                uint32_t mask = state.dmr.lists[ch_snap.nxdn_ran - 1].mask;

                for (uint8_t i = 0; i < DMR_CONTACT_MAX; i++)
                {
                    uint32_t id = state.dmr.contacts[i].id;

                    if ((mask & (1ul << i)) == 0 || id == 0 ||
                        (id & DMR_CONTACT_PRIVATE) != 0)
                        continue;
                    if (dmr_ntg < DMR_CONTACT_MAX)
                        dmr_tg[dmr_ntg++] = id & DMR_ID_MAX;
                }
            }
#endif
            memset(dv_snap.dstar_my, ' ', 8);
            memcpy(dv_snap.dstar_my, set_snap.callsign, 8);
            memset(dv_snap.ysf_src, ' ', 10);
            memcpy(dv_snap.ysf_src, set_snap.callsign, 10);
            /*
             * Own addresses from the channel's identity: NXDN source and
             * dPMR own ID (the channel's own are no longer used), DMR ID,
             * D-STAR MY and suffix, C4FM source.
             */
            {
                identity_t id;

                identity_resolve(&state.identities, snap_identity, &id);
                identity_applyDv(&dv_snap, &id, ch_snap.mode == OPMODE_DMR
#ifdef CONFIG_P25_RX
                                 || ch_snap.mode == OPMODE_P25
#endif
                                 );
            }
#ifdef CONFIG_P25_RX
            /*
             * P25 keeps its NAC where NXDN kept its source, which the
             * identity has just overwritten: the identity's NXDN ID
             * became the NAC and every call was dropped. A memory
             * channel's NAC is put back; a VFO has none to edit, so it
             * hears every NAC and sends $293 (0). The unit ID is the
             * DMR ID (dmr above), the radio's when the identity has none.
             */
            if (ch_snap.mode == OPMODE_P25)
            {
                /*
                 * The channel's NAC, a VFO's too (Settings > Digital >
                 * P25, quick menu 1). Past 12 bits it is an old NXDN
                 * ID: the default.
                 */
                dv_snap.nxdn_src = (ch_snap.nxdn_src <= 0xFFFu)
                                       ? ch_snap.nxdn_src : 0;
                if (dv_snap.dpmr_own == 0)
                    dv_snap.dpmr_own = state.dmr.my_id;
            }
#endif
            state.dv = dv_snap;
#endif
            tone_en  = state.tone_enabled;
            /*
             * Hard lockout: this channel or mode never transmits, message
             * packets included. The PTT gate is closed too on the screens
             * outside VFO/MEM.
             */
            tx_disable = ch_snap.rx_only || rx_only_side ||
                         !freq_mode_tx_allowed(ch_snap.mode);
#ifdef CONFIG_DVAUTO
            if (ch_snap.mode == OPMODE_AUTO)
                tx_disable = true;
#endif
            ptt_disable = tx_disable || state.pttDisable;
#ifdef CONFIG_TETRA
            memcpy(ui_grp_snap, state.tetra_groups, sizeof(ui_grp_snap));
            memcpy(ui_list_snap, state.tetra_lists, sizeof(ui_list_snap));
#endif
            /*
             * Source callsign (M17, at most 9 characters): that of the
             * channel's identity, then the default identity's, then the
             * callsign of the settings.
             */
            memset(src_snap, 0, sizeof(src_snap));
            strncpy(src_snap, set_snap.callsign, sizeof(src_snap));
#ifdef CONFIG_IDENTITIES
            {
                identity_t id;
                size_t     n = 0;

                identity_resolve(&state.identities, snap_identity, &id);
                while (n < sizeof(src_snap) && id.callsign[n] != '\0' &&
                       id.callsign[n] != ' ')
                    n++;
                if (n > 0)
                {
                    memset(src_snap, 0, sizeof(src_snap));
                    memcpy(src_snap, id.callsign, n);
                }
            }
#endif
            pthread_mutex_unlock(&state_mutex);

            pthread_mutex_lock(&rtx_mutex);
            rtxStatus_t cfg_was = rtx_cfg;
            rtx_cfg.opMode      = ch_snap.mode;
            rtx_cfg.bandwidth   = ch_snap.bandwidth;
            rtx_cfg.rxFrequency = ch_snap.rx_frequency;
            rtx_cfg.txFrequency = ch_snap.tx_frequency;
            rtx_cfg.txPower     = ch_snap.power;
            rtx_cfg.sqlLevel    = set_snap.sqlLevel;

            if (ch_snap.mode == OPMODE_FM)
            {
                fmToneType_t rx_type = fm_tone_type(&ch_snap.fm, false);
                fmToneType_t tx_type = fm_tone_type(&ch_snap.fm, true);

                rtx_cfg.rxToneEn = (rx_type != FM_TONE_OFF);
                rtx_cfg.rxTone   = fm_tone_value(&ch_snap.fm, false);
                rtx_cfg.rxDcs    = (rx_type >= FM_TONE_DCS_N);
                rtx_cfg.txToneEn = (tx_type != FM_TONE_OFF);
                rtx_cfg.txTone   = fm_tone_value(&ch_snap.fm, true);
                rtx_cfg.txDcs    = (tx_type >= FM_TONE_DCS_N);
                rtx_cfg.toneEn   = tone_en;
                rtx_cfg.toneHz   =
                    tone_burst_freq(set_snap.tone_burst);
            }
            else
            {
                rtx_cfg.rxToneEn = 0;
                rtx_cfg.rxTone   = 0;
                rtx_cfg.txToneEn = 0;
                rtx_cfg.txTone   = 0;
                rtx_cfg.rxDcs    = 0;
                rtx_cfg.txDcs    = 0;
                rtx_cfg.toneEn   = false;
            }

            rtx_cfg.txDisable = tx_disable;
            rtx_cfg.pttDisable = ptt_disable;

            /*
             * TX frequency correction (Settings > Radio), every mode:
             * the radio driver moves the transmitter alone. The nominal
             * frequency stays for the band check and the protocols
             * (dPMR channel code, DMR keys by frequency).
             */
            rtx_cfg.txFreqCorr = (int16_t) tx_freq_corr_hz(set_snap.txFreqCorr);

            /*
             * Microphone gains (Settings > Radio), FM and digital, read
             * by the audio paths as they transmit (core/mic_gain.h).
             */
            mic_gain_set_db(set_snap.micGain);
            mic_gain_dig_set_db(set_snap.micGainDig);
            mic_noise_set_on(!set_snap.micNoiseOff);


            /*
             * An app runs the radio in its own mode, without CTCSS/DCS.
             * PTT is not read there: an app that transmits keys up by
             * itself, where the channel allows it (txDisable kept).
             */
            if (app_mode != OPMODE_NONE)
            {
                rtx_cfg.opMode      = app_mode;
                rtx_cfg.rxFrequency = (freq_t) ((int64_t) rtx_cfg.rxFrequency
                                                + app_offset);
                rtx_cfg.rxToneEn    = 0;
                rtx_cfg.txToneEn    = 0;
                rtx_cfg.toneEn      = false;
#ifdef CONFIG_APPS
                /*
                 * An app that sends (KISS TNC) keys the PA itself. The UI
                 * closes the PTT gate on every screen outside VFO/MEM,
                 * including the app's.
                 */
                if (app_mode == OPMODE_APP
                    && (app_host_flags() & OAPP_F_TX))
                    rtx_cfg.txDisable = ch_snap.rx_only ||
                        !freq_tx_permitted(rtx_cfg.txFrequency, false);
#endif
            }

            /*
             * CAN belongs to the channel on the air. The module letter
             * is the LSF destination. Empty means broadcast, shown as ALL.
             */
            rtx_cfg.can = (ch_snap.mode == OPMODE_M17) ? ch_snap.m17.txCan : 0;
            rtx_cfg.canRxEn = set_snap.m17_can_rx;
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
            rtx_cfg.dv = dv_snap;
#endif
#ifdef CONFIG_DMR
            memcpy(rtx_cfg.dmr_tg, dmr_tg, sizeof(dmr_tg));
            rtx_cfg.dmr_ntg = dmr_ntg;
            rtx_cfg.dmr_moni = dmr_moni;
            rtx_cfg.dmr_contacts = state.dmr.contacts;
#endif
            memset(rtx_cfg.source_address, 0,
                   sizeof(rtx_cfg.source_address));
            memcpy(rtx_cfg.source_address, src_snap, sizeof(src_snap));
            memset(rtx_cfg.destination_address, 0,
                   sizeof(rtx_cfg.destination_address));
            if (ch_snap.mode == OPMODE_M17)
            {
                char mod = channel_m17_module(&ch_snap);

                if (mod != '\0')
                    rtx_cfg.destination_address[0] = mod;
            }

#ifdef CONFIG_TETRA
            rtx_cfg.tetra_issi = ch_snap.tetra.issi;
            rtx_cfg.tetra_ngroups = 0;
            rtx_cfg.tetra_promiscuous = true;

            if (ch_snap.mode == OPMODE_TETRA)
            {
                uint8_t li = ch_snap.tetra.list_index;
                uint16_t mask = 0;

                /*
                 * listen_all or unset list keeps promiscuous decode.
                 * Otherwise resolve list_index → directory mask → GSSIs.
                 */
                if (!ch_snap.tetra.listen_all && li >= 1 &&
                    li <= TETRA_LIST_MAX)
                    mask = ui_list_snap[li - 1].mask;

                uint32_t gssi = chan_dst_tetraGssi(&ch_snap);

                if (gssi != 0)
                {
                    /* One group typed on the channel, no list */
                    rtx_cfg.tetra_promiscuous = false;
                    rtx_cfg.tetra_groups[0] = gssi;
                    rtx_cfg.tetra_ngroups = 1;
                }
                else if (ch_snap.tetra.listen_all || mask == 0)
                {
                    rtx_cfg.tetra_promiscuous = true;
                }
                else
                {
                    rtx_cfg.tetra_promiscuous = false;
                    for (uint8_t i = 0; i < TETRA_GROUP_MAX; i++)
                    {
                        if ((mask & (1u << i)) == 0)
                            continue;
                        if (ui_grp_snap[i].gssi == 0)
                            continue;
                        rtx_cfg.tetra_groups[rtx_cfg.tetra_ngroups++] =
                            ui_grp_snap[i].gssi;
                    }
                    if (rtx_cfg.tetra_ngroups == 0)
                        rtx_cfg.tetra_promiscuous = true;
                }
            }
#endif

            /*
             * Only the TX lockout changed (a menu opened or closed, an
             * RX-only screen): the receiver is left as it is. A full
             * configuration starts the receivers again and could lose a
             * call in progress, and dual watch then went to the other
             * VFO once the menu was closed.
             */
            rtxStatus_t cfg_cmp = rtx_cfg;
            bool gate_changed = cfg_was.txDisable != rtx_cfg.txDisable ||
                                cfg_was.pttDisable != rtx_cfg.pttDisable;
            bool gate_only;

            /*
             * Nothing changed at all: a resync asked on purpose (the end
             * of a spectrum sweep or a roaming probe, which left the RTX
             * in FM). That one stays a whole configuration.
             */
            cfg_was.txDisable  = 0;
            cfg_was.pttDisable = 0;
            cfg_cmp.txDisable  = 0;
            cfg_cmp.pttDisable = 0;
            gate_only = gate_changed &&
                        memcmp(&cfg_was, &cfg_cmp, sizeof(cfg_cmp)) == 0;
            pthread_mutex_unlock(&rtx_mutex);

            if (gate_only)
                rtx_setTxGate(rtx_cfg.txDisable, rtx_cfg.pttDisable);
            else
                rtx_configure(&rtx_cfg);
            sync_rtx = false;
        }

        /*
         * Software dual watch: may request another rtx sync next loop.
         * Leave it idle during a spectrum sweep, or it retunes the VFO.
         */
        pthread_mutex_lock(&state_mutex);
        if(!spectrum_is_active() && !scan_is_on())
            dual_watch_task(&sync_rtx);
        scan_task(&sync_rtx);
        roam_task(&sync_rtx);
        pthread_mutex_unlock(&state_mutex);

        // Update UI and render on screen, if necessary
        if(ui_updateGUI() == true)
        {
            gfx_render();
        }

#ifdef PLATFORM_LINUX
        stack_guard_check(&stack_guard);
#endif

        // 40Hz update rate for keyboard and UI
        time += 25;
        sleepUntil(time);
    }

    ui_terminate();
    gfx_terminate();

    #if defined(CONFIG_MESSAGES)
    messages_terminate();
    #endif

    return NULL;
}

/**
 * \internal Thread managing the device and update the global state variable.
 */
void *main_thread(void *arg)
{
    (void) arg;

    long long time = 0;

    #if defined(CONFIG_GPS)
    const struct gpsDevice *gps = platform_initGps();
    if(gps != NULL)
        state.gpsDetected = true;
    #endif

    while(state.devStatus != SHUTDOWN)
    {
        time = getTick();

        #if defined(PLATFORM_TTWRPLUS)
        pmu_handleIRQ();
        #endif

        // Check if power off is requested
        pthread_mutex_lock(&state_mutex);
        if(platform_pwrButtonStatus() == false)
            state.devStatus = SHUTDOWN;
        pthread_mutex_unlock(&state_mutex);

        // Run GPS task
        #if defined(CONFIG_GPS)
        gps_task(gps);
        #endif

        // Run state update task
        state_task();

        // Run this loop once every 5ms
        time += 5;
        sleepUntil(time);
    }

    return NULL;
}

/**
 * \internal Thread for RTX management.
 */
void *rtx_threadFunc(void *arg)
{
    (void) arg;

#ifdef PLATFORM_LINUX
    stack_guard_t stack_guard;

    stack_guard_arm(&stack_guard, "RTX", RTX_THREAD_STKSIZE,
                    __builtin_frame_address(0));
#endif

    rtx_init(&rtx_mutex);
#ifdef PLATFORM_LINUX
    stack_guard_check(&stack_guard);
#endif

    while(state.devStatus == RUNNING)
    {
        rtx_task();
#ifdef PLATFORM_LINUX
        stack_guard_check(&stack_guard);
#endif
    }

    rtx_terminate();

    return NULL;
}

/**
 * \internal This function creates all the system tasks and mutexes.
 */
void create_threads()
{
#if defined(__ZEPHYR__) && \
    (defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR))
    /*
     * The vocoder stack does not fit in the SRAM left for newlib.
     * PSRAM is up before the threads are created.
     */
    static uint8_t rtx_stk[RTX_THREAD_STKSIZE]
        __attribute__((section(".psram_section.mbe"), aligned(8)));
#endif
    // Create RTX state mutex
    pthread_mutex_init(&rtx_mutex, NULL);

    // Create rtx radio thread
    pthread_attr_t rtx_attr;
    pthread_attr_init(&rtx_attr);

    #ifndef __ZEPHYR__
    pthread_attr_setstacksize(&rtx_attr, RTX_THREAD_STKSIZE);
    #elif defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR)
    pthread_attr_setstack(&rtx_attr, rtx_stk, sizeof(rtx_stk));
    #else
    void *rtx_thread_stack = malloc(RTX_THREAD_STKSIZE * sizeof(uint8_t));
    pthread_attr_setstack(&rtx_attr, rtx_thread_stack, RTX_THREAD_STKSIZE);
    #endif

    #ifdef _MIOSIX
    // Max priority for RTX thread when running with miosix rtos
    struct sched_param param;
    param.sched_priority = THREAD_PRIO_HIGH;
    pthread_attr_setschedparam(&rtx_attr, &param);
    #endif

    pthread_t rtx_thread;
#ifdef PLATFORM_LINUX
    thread_create(&rtx_thread, &rtx_attr, rtx_threadFunc, "RTX");
#else
    pthread_create(&rtx_thread, &rtx_attr, rtx_threadFunc, NULL);
#endif

    // Create UI thread
    pthread_attr_t ui_attr;
    pthread_attr_init(&ui_attr);

    #ifndef __ZEPHYR__
    pthread_attr_setstacksize(&ui_attr, UI_THREAD_STKSIZE);
    #else
    void *ui_thread_stack = malloc(UI_THREAD_STKSIZE * sizeof(uint8_t));
    pthread_attr_setstack(&ui_attr, ui_thread_stack, UI_THREAD_STKSIZE);
    #endif

    pthread_t ui_thread;
#ifdef PLATFORM_LINUX
    thread_create(&ui_thread, &ui_attr, ui_threadFunc, "UI");
#else
    pthread_create(&ui_thread, &ui_attr, ui_threadFunc, NULL);
#endif
}
