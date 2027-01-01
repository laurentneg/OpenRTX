/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan.h"
#include "core/ui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "core/event.h"
#include "core/dv_config.h"
#include "core/state.h"
#include "core/battery.h"
#include "core/freq_step.h"
#include "core/spectrum.h"
#include "core/identity.h"
#include "core/mem_list.h"
#include "core/vfo_store.h"
#include "hwconfig.h"
#include "interfaces/platform.h"
#include "interfaces/nvmem.h"
#include "interfaces/cps_io.h"
#include "interfaces/delays.h"
#ifdef CONFIG_NVM_SAVE_ON_CHANGE
#include "core/crc.h"
#endif

state_t state;
pthread_mutex_t state_mutex;
static long long int lastUpdate = 0;

/* Updates of 100ms the battery gets to recover after a transmission. */
#define BAT_TX_HOLD 30
static uint32_t bat_acc;
static uint8_t bat_hold;

/*
 * The screen saved with side A: its memory screen (MAIN_MEM == 2 in the
 * default UI, the one value state_init() reads back) when A is on a
 * memory channel, never when A is a VFO.
 */
static uint8_t _state_screenA(const vfoStore_t *st)
{
    if (st->mem_a)
        return 2;
    return (state.ui_screen == 2) ? 0 : state.ui_screen;
}

/* VFO B's memory channel, saved with the settings (settings.dwMem). */
static void _state_keepDwMem(const vfoStore_t *st)
{
    unsigned bank = st->bank_en_b ? st->bank_b + 1u : 0u;

    if (bank > 0x3Fu)
        bank = 0;
    state.settings.dwMem = (uint8_t) (0x80u | (bank << 1) |
                                      (st->mem_b ? 1u : 0u));
    state.settings.dwMemIndex = st->index_b;
}

/*
 * Channel number of a saved memory index: with a bank, the index is a
 * rank in it. A bank that is gone is dropped.
 */
static int _state_savedChannel(uint16_t index, bool *bank_enabled,
                               uint16_t bank)
{
    bankHdr_t hdr;

    if (*bank_enabled && mem_bankHeader(&hdr, bank) == -1)
        *bank_enabled = false;
    return *bank_enabled ? mem_bankChannel(bank, index) : (int) index;
}

// Commonly used frequency steps, expressed in Hz
const uint32_t freq_steps[] = { 1000,  5000,  6250,  FREQ_STEP_8K33,
                                10000, 12500, 15000, 20000,
                                25000, 50000, 100000 };
const size_t n_freq_steps = sizeof(freq_steps) / sizeof(freq_steps[0]);

void state_init()
{
    pthread_mutex_init(&state_mutex, NULL);

    /*
     * Try loading settings from nonvolatile memory and default to sane values
     * in case of failure.
     */
    if (nvm_readSettings(&state.settings) < 0) {
        state.settings = default_settings;
    }

    /* Settings saved before the spectrum fields existed hold anything. */
    state.settings.spectrum_bins =
        spectrum_bins_sanitize(state.settings.spectrum_bins);
    if (state.settings.spectrum_jump < SPECTRUM_JUMP_MIN ||
        state.settings.spectrum_jump > SPECTRUM_JUMP_MAX)
        state.settings.spectrum_jump = SPECTRUM_JUMP_DEFAULT;
    if (state.settings.spectrum_view >= SPEC_VIEW_COUNT)
        state.settings.spectrum_view = SPEC_VIEW_SPECTRUM;
    if (state.settings.specSql < SPECTRUM_FLOOR_DBM ||
        state.settings.specSql > SPECTRUM_CEIL_DBM)
        state.settings.specSql = SPECTRUM_SQL_DEFAULT_DBM;
    if (state.settings.header_style > HEADER_COMPACT)
        state.settings.header_style = HEADER_FULL;

    /*
     * Try loading VFO configuration from nonvolatile memory and default to sane
     * values in case of failure.
     */
    if (nvm_readVfoChannelData(&state.channel) < 0) {
        state.channel = cps_getDefaultChannel();
    }

    if (nvm_readDwChannelData(&state.dw_channel) < 0) {
        state.dw_channel = cps_getDefaultChannel();
    }

    if (nvm_readTetraGroups(state.tetra_groups) < 0) {
        memset(state.tetra_groups, 0, sizeof(state.tetra_groups));
    }

    if (nvm_readTetraLists(state.tetra_lists) < 0) {
        memset(state.tetra_lists, 0, sizeof(state.tetra_lists));
    }

    if (nvm_readDvConfig(&state.dv) < 0 || state.dv.dstar_my[0] == '\0')
        dv_config_defaults(&state.dv, state.settings.callsign);

    if (nvm_readDmrConfig(&state.dmr) < 0 || state.dmr.my_id == 0)
        dmr_config_defaults(&state.dmr);

    /* First start with identities: the global values become "Default". */
    if (nvm_readIdentities(&state.identities) < 0)
        memset(&state.identities, 0, sizeof(state.identities));
    if (identity_migrate(&state.identities, state.settings.callsign,
                         &state.dv, state.dmr.my_id))
        nvm_writeIdentities(&state.identities);
    /*
     * Splash and M17 use settings.callsign. The source of truth is the
     * default identity: keep settings in step (and persist if it lagged).
     */
    {
        identity_t id;
        char       call[sizeof(state.settings.callsign)];
        size_t     n = 0;

        identity_resolve(&state.identities, 0, &id);
        while (n < IDENTITY_CALL_LEN && n + 1 < sizeof(call) &&
               id.callsign[n] != '\0' && id.callsign[n] != ' ')
        {
            call[n] = id.callsign[n];
            n++;
        }
        call[n] = '\0';
        if (n > 0 &&
            strncmp(state.settings.callsign, call, sizeof(call)) != 0)
        {
            memset(state.settings.callsign, 0,
                   sizeof(state.settings.callsign));
            memcpy(state.settings.callsign, call, n);
            nvm_writeSettings(&state.settings);
        }
    }

    /* First start: the preset scan ranges. */
    if (nvm_readScanRanges(&state.scan_ranges) < 0)
        scan_ranges_defaults(&state.scan_ranges);
    if (nvm_readScanBanks(&state.scan_banks) < 0)
    {
        memset(&state.scan_banks, 0, sizeof(state.scan_banks));
        state.scan_banks.flags = SCAN_BANKS_VALID;
    }

    /*
     * Initialise remaining fields
     */
#ifdef CONFIG_RTC
    state.time = platform_getCurrentTime();
#endif
    state.v_bat = platform_getVbat();
    bat_acc = (uint32_t)state.v_bat << 8;
    state.charge = battery_getCharge(state.v_bat);
    state.rssi = -127.0f;
    state.volume = platform_getVolumeLevel();

    state.channel_index = 0; // Set default channel index (it is 0-based)
    state.dw_channel_index = 0;
    state.channel_is_mem = false;
    state.dw_is_mem = false;
    state.bank_enabled = false;
    state.bank = 0;
    state.dw_bank_enabled = false;
    state.dw_bank = 0;
    state.rtxStatus = RTX_OFF;
    state.emergency = false;
    state.pttDisable = false;
    state.step_index = FREQ_STEP_DEFAULT; // Default frequency step 12.5kHz
    state.dw_side_b = false;
    state.dw_focus_b = false;
    state.dw_last_activity = 0;
    state.vfo_channel = state.channel;
    state.dw_vfo_channel = state.dw_channel;
    state.tuner_mode = VFO;

    uint16_t saved_index = 0;
    uint8_t  saved_screen = 0;
    bool     saved_bank_en = false;
    uint16_t saved_bank = 0;
    if (nvm_readUiChannelState(&saved_index, &saved_screen,
                               &saved_bank_en, &saved_bank) == 0) {
        state.channel_index = saved_index;
        state.bank_enabled  = saved_bank_en;
        state.bank          = saved_bank;
        /* MAIN_MEM == 2 in the default UI */
        if (saved_screen == 2) {
            channel_t ch;
            int num = _state_savedChannel(state.channel_index,
                                          &state.bank_enabled, state.bank);
            if (num >= 0 && cps_readChannel(&ch, (uint16_t) num) == 0) {
                state.channel        = ch;
                state.channel_is_mem = true;
                state.ui_screen      = saved_screen;
                state.tuner_mode     = CH;
            }
        }
    }

    /*
     * VFO B was on a memory channel: load it again, its VFO snapshot is
     * what was read into dw_channel. It came back as a frequency before.
     */
    if ((state.settings.dwMem & 0x80u) != 0) {
        uint8_t bank = (state.settings.dwMem >> 1) & 0x3Fu;

        state.dw_bank_enabled = bank != 0;
        state.dw_bank = (bank != 0) ? bank - 1u : 0u;
    }
    if ((state.settings.dwMem & 0x81u) == 0x81u) {
        channel_t ch;
        int num = _state_savedChannel(state.settings.dwMemIndex,
                                      &state.dw_bank_enabled, state.dw_bank);
        if (num >= 0 && cps_readChannel(&ch, (uint16_t) num) == 0) {
            state.dw_vfo_channel   = state.dw_channel;
            state.dw_channel       = ch;
            state.dw_channel_index = state.settings.dwMemIndex;
            state.dw_is_mem        = true;
        }
    }

    // Force brightness field to be in range 0 - 100
    if (state.settings.brightness > 100) {
        state.settings.brightness = 100;
    }
}

void state_terminate()
{
    // Never store a brightness of 0 to avoid booting with a black screen
    if (state.settings.brightness == 0) {
        state.settings.brightness = 5;
    }

    /*
     * Persist the VFO snapshots, side A then side B whatever side the
     * receiver is on; a memory side must not overwrite its VFO.
     */
    vfoStore_t st;

    vfo_store_get(&state, NULL, false, 0, true, &st);
    _state_keepDwMem(&st);
    nvm_writeSettingsAndVfo(&state.settings, st.vfo_a);
    nvm_writeDwChannelData(st.vfo_b);
    nvm_writeTetraGroups(state.tetra_groups);
    nvm_writeTetraLists(state.tetra_lists);
    nvm_writeUiChannelState(st.index_a, _state_screenA(&st),
                            st.bank_en_a, st.bank_a);
    nvm_flush();
    pthread_mutex_destroy(&state_mutex);
}

#ifdef CONFIG_NVM_SAVE_ON_CHANGE
/*
 * Settings and VFO saved some seconds after they last changed, for radios
 * where saving at power off is not reliable.
 */
#define SAVE_CHECK_MS 1000
#define SAVE_DELAY_MS 5000
#define SAVE_RETRY_MS 60000 /* After a failed save */

uint32_t state_nvmSaves;
static uint32_t savedCrc;   /* What is stored, or was loaded at boot */
static uint32_t pendingCrc; /* Changed contents waiting to settle */
static long long pendingSince;
static long long lastCheck;
static bool crcKnown;

static void saveOnChange()
{
    long long now = getTick();
    if ((now - lastCheck) < SAVE_CHECK_MS)
        return;
    lastCheck = now;

    settings_t settings;
    channel_t vfo;
    pthread_mutex_lock(&state_mutex);
    settings = state.settings;
    vfo = state.channel;
    pthread_mutex_unlock(&state_mutex);

    // Never store a brightness of 0, as in state_terminate()
    if (settings.brightness == 0)
        settings.brightness = 5;

    uint32_t crc = ((uint32_t)crc_ccitt(&settings, sizeof(settings)) << 16)
                 | crc_ccitt(&vfo, sizeof(vfo));
    if (!crcKnown) {
        savedCrc = pendingCrc = crc;
        crcKnown = true;
        return;
    }
    if (crc == savedCrc)
        return;
    if (crc != pendingCrc) {
        pendingCrc = crc;
        pendingSince = now;
        return;
    }
    if ((now - pendingSince) < SAVE_DELAY_MS)
        return;

    if (nvm_writeSettingsAndVfo(&settings, &vfo) == 0) {
        savedCrc = crc;
        state_nvmSaves++;
    } else {
        /* Do not hammer the flash: try again later */
        pendingSince = now + SAVE_RETRY_MS - SAVE_DELAY_MS;
    }
}
#endif

void state_task()
{
    // Update radio state once every 100ms
    if ((getTick() - lastUpdate) < 100)
        return;

    lastUpdate = getTick();

    pthread_mutex_lock(&state_mutex);

    /*
     * Low-pass filtering of the battery voltage, with a time constant of 5s.
     *
     * NOTE: GD77 and DM-1801 already have an hardware low-pass filter on the
     * vbat pin. Adding also the digital one seems to cause more troubles than
     * benefits.
     */
    uint16_t vbat = platform_getVbat();
#if defined(PLATFORM_GD77) || defined(PLATFORM_DM1801)
    state.v_bat = vbat;
#else
    /*
     * The PA pulls the voltage down: keep the value from before the
     * transmission until the battery has recovered. 0 is a failed reading.
     */
    if (rtx_getStatus()->opStatus == TX)
        bat_hold = BAT_TX_HOLD;
    else if (bat_hold > 0)
        bat_hold--;
    if ((bat_hold == 0) && (vbat != 0))
        state.v_bat = battery_filter(&bat_acc, vbat);
#endif

    /*
     * Update volume level, as a 50% average between previous value and a new
     * read of the knob position. This gives a good reactivity while preventing
     * the volume level to jitter when the knob is not being moved.
     */
    uint16_t vol = platform_getVolumeLevel() + state.volume;
    state.volume = vol / 2;

    state.charge = battery_getCharge(state.v_bat);
    /* Read after platform_getVbat(), which samples the charge input. */
    state.charging = platform_isCharging();
    state.charged = platform_isCharged();
    /* The charger raises the voltage: 100% is for the end of the charge. */
    if (state.charged)
        state.charge = 100;
    else if (state.charging && state.charge > 99)
        state.charge = 99;
    state.rssi = rtx_getRssi();

#ifdef CONFIG_RTC
    state.time = platform_getCurrentTime();
#endif

#if defined(PLATFORM_C62)
    {
        const channel_t *scan_ch = NULL;
        bool scan_mem = false;
        uint16_t scan_idx = 0;
        vfoStore_t st;

        if (!scan_home(&scan_ch, &scan_mem, &scan_idx))
            scan_ch = NULL;
        vfo_store_get(&state, scan_ch, scan_mem, scan_idx,
                      scan_on_scan_side(), &st);
        _state_keepDwMem(&st);

        nvm_writeSettingsAndVfo(&state.settings, st.vfo_a);
        nvm_writeDwChannelData(st.vfo_b);
        nvm_writeTetraGroups(state.tetra_groups);
        nvm_writeTetraLists(state.tetra_lists);
        nvm_writeDvConfig(&state.dv);
        nvm_writeDmrConfig(&state.dmr);
        nvm_writeUiChannelState(st.index_a, _state_screenA(&st),
                                st.bank_en_a, st.bank_a);
    }
#endif

    pthread_mutex_unlock(&state_mutex);

    /* Flash write stays outside the state lock. */
    nvm_poll();

    ui_pushEvent(EVENT_STATUS, 0);

#ifdef CONFIG_NVM_SAVE_ON_CHANGE
    saveOnChange();
#endif
}

void state_resetSettingsAndVfo()
{
    state.settings = default_settings;
    state.channel = cps_getDefaultChannel();
    state.dw_channel = cps_getDefaultChannel();
    state.vfo_channel = state.channel;
    state.dw_vfo_channel = state.dw_channel;
    state.channel_is_mem = false;
    state.dw_is_mem = false;
    state.dw_channel_index = 0;
    memset(state.tetra_groups, 0, sizeof(state.tetra_groups));
    memset(state.tetra_lists, 0, sizeof(state.tetra_lists));
    dv_config_defaults(&state.dv, state.settings.callsign);
    dmr_config_defaults(&state.dmr);
    memset(&state.identities, 0, sizeof(state.identities));
    identity_migrate(&state.identities, state.settings.callsign, &state.dv,
                     state.dmr.my_id);
    nvm_writeIdentities(&state.identities);
    scan_ranges_defaults(&state.scan_ranges);
    nvm_writeScanRanges(&state.scan_ranges);
    memset(&state.scan_banks, 0, sizeof(state.scan_banks));
    state.scan_banks.flags = SCAN_BANKS_VALID;
    nvm_writeScanBanks(&state.scan_banks);
    state.dw_side_b = false;
    state.dw_focus_b = false;
    state.settings.dual_watch = 0;
}
