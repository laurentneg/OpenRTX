/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef STATE_H
#define STATE_H

#include "core/datatypes.h"
#include "core/settings.h"
#include <pthread.h>
#include <stdbool.h>
#include "core/cps.h"
#include "core/dv_config.h"
#include "core/identity.h"
#include "core/scan_ranges.h"
#include "core/scan_banks.h"
#include "core/gps.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Part of this structure has been commented because the corresponding
 * functionality is not yet implemented.
 * Uncomment once the related feature is ready
 */
typedef struct {
    uint8_t devStatus;
    datetime_t time;
    uint16_t v_bat;
    uint8_t charge;
    bool charging;      // charger connected (platform_isCharging)
    bool charged;       // charger connected, battery full
    rssi_t rssi;
    uint8_t volume;

    uint8_t ui_screen;
    uint8_t tuner_mode;

    uint16_t channel_index;
    uint16_t dw_channel_index;  // Memory index of dw_channel
    channel_t channel;
    channel_t vfo_channel;
    channel_t dw_vfo_channel;   // VFO snapshot of the secondary side
    channel_t dw_channel;       // Dual-watch secondary channel (B)
    bool channel_is_mem;        // state.channel is a loaded memory
    bool dw_is_mem;             // dw_channel is a loaded memory
    /*
     * Bank in use, one per VFO: this pair goes with channel, the dw_ pair
     * with dw_channel. They follow the A/B swap as the memory index does.
     */
    bool bank_enabled;
    uint16_t bank;
    bool dw_bank_enabled;
    uint16_t dw_bank;
    uint8_t rtxStatus;
    bool tone_enabled;

    bool emergency;
    settings_t settings;
    gps_t gps_data;
    bool gps_set_time;
    bool gpsDetected;
    bool backup_eflash;
    bool restore_eflash;
    bool pttDisable;
    uint8_t step_index;

    bool dw_side_b;             // Dual watch RX side: false = A, true = B
    bool dw_focus_b;            // Dual watch edit/TX focus: false = A, true = B
    long long dw_last_activity; // Tick of last RX activity (dual watch)
    /*
     * An app (Menu > Apps) running the receiver in its own mode: the
     * channel is not changed, the RTX is given app_opmode and the RX
     * frequency moved by app_rx_offset. OPMODE_NONE (0) when no app runs.
     */
    uint8_t app_opmode;
    int32_t app_rx_offset;
    tetraGroup_t tetra_groups[TETRA_GROUP_MAX];
    tetraGroupList_t tetra_lists[TETRA_LIST_MAX];
    dvConfig_t dv;          /* D-STAR, NXDN and dPMR addresses */
    dmrConfig_t dmr;        /* DMR ID, contacts, receive lists */
    identityTable_t identities; /* named identities, see core/identity.h */
    scanRangeTable_t scan_ranges; /* VFO scan ranges, core/scan_ranges.h */
    scanBankTable_t scan_banks;   /* banks and skip, core/scan_banks.h  */
} state_t;

extern const uint32_t freq_steps[];
extern const size_t n_freq_steps;
#define FREQ_STEP_DEFAULT 5 /* 12.5 kHz in freq_steps[] */

enum TunerMode {
    VFO = 0,
    CH,
    SCAN,
    CHSCAN,
};

enum RtxStatus {
    RTX_OFF = 0,
    RTX_RX,
    RTX_TX,
};

enum DeviceStatus {
    PWROFF = 0,
    STARTUP,
    RUNNING,
    DATATRANSFER,
    SHUTDOWN,
};

extern state_t state;
extern pthread_mutex_t state_mutex;

/**
 * Initialise radio state mutex and radio state variable, reading the
 * informations from device drivers.
 */
void state_init();

/**
 * Terminate the radio state saving persistent settings to flash and destroy
 * the state mutex.
 */
void state_terminate();

/**
 * Update radio state fetching data from device drivers.
 */
void state_task();

#ifdef CONFIG_NVM_SAVE_ON_CHANGE
/**
 * Number of times settings and VFO were saved since boot, by the periodic
 * save that follows a change (CONFIG_NVM_SAVE_ON_CHANGE).
 */
extern uint32_t state_nvmSaves;
#endif

/**
 * Reset the fields of radio state containing user settings and VFO channel.
 */
void state_resetSettingsAndVfo();

#ifdef __cplusplus
} // extern "C"
#endif

#endif /* STATE_H */
