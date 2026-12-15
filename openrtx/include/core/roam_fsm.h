/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef ROAM_FSM_H
#define ROAM_FSM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Decisions of the roaming of a bank (core/roam.h): the channels of one
 * network, the receiver on the strongest. No radio here, only time,
 * readings and choices, so the host tests can drive it.
 *
 * While listening, a probe (an RSSI reading of every channel of the
 * bank) is asked for every check_ms, or sooner when the signal stays
 * under weak_dbm for weak_ms or the digital receiver loses its sync
 * sync_losses times within sync_window_ms. Never during voice or TX,
 * nor within quiet_ms after them, nor within grace_ms after a tune.
 * The probe moves to another channel only when it is hyst_db stronger
 * than the current one, read in the same probe.
 */

#define ROAM_LOSS_MAX 8

typedef enum
{
    ROAM_IDLE = 0,      /**< not roaming                          */
    ROAM_LISTEN,        /**< on a channel, watching it            */
    ROAM_PROBE          /**< the channels are being read          */
}
roamPhase_t;

typedef enum
{
    ROAM_ACT_NONE = 0,
    ROAM_ACT_PROBE,     /**< read every channel, then roam_fsm_pick */
    ROAM_ACT_ABORT      /**< leave the probe, back on the channel   */
}
roamAction_t;

typedef enum
{
    ROAM_WHY_NONE = 0,
    ROAM_WHY_START,     /**< bank selected: take the strongest      */
    ROAM_WHY_PERIODIC,
    ROAM_WHY_WEAK,
    ROAM_WHY_SYNC
}
roamWhy_t;

typedef struct
{
    uint32_t check_ms;        /**< periodic check                      */
    int16_t  weak_dbm;        /**< under it the signal is weak         */
    uint32_t weak_ms;         /**< weak that long starts a check       */
    uint32_t quiet_ms;        /**< after voice or TX, no check before  */
    uint32_t grace_ms;        /**< after a tune or probe, no judging   */
    uint32_t retry_ms;        /**< first gap between weak/sync checks  */
    uint8_t  sync_losses;     /**< that many losses ...                */
    uint32_t sync_window_ms;  /**< ... within that window              */
    int16_t  hyst_db;         /**< margin to move to another channel   */
    int16_t  floor_dbm;       /**< nothing to take under it            */
}
roamCfg_t;

typedef struct
{
    roamCfg_t   cfg;
    roamPhase_t phase;
    roamWhy_t   why;          /**< what asked for the probe            */
    uint8_t     n;            /**< channels of the bank                */
    uint8_t     cur;          /**< the one listened to                 */
    long long   last_probe;
    long long   last_voice;
    long long   tuned_at;
    long long   weak_since;   /**< -1 when not weak                    */
    long long   loss[ROAM_LOSS_MAX];
    uint8_t     loss_n;
    uint32_t    retry;        /**< current gap between triggered checks */
    uint32_t    probes;       /**< probes done                         */
    uint32_t    moves;        /**< channel changes                     */
}
roamFsm_t;

typedef struct
{
    long long now;
    bool      voice;          /**< voice received on the channel       */
    bool      ptt;            /**< transmitting, or PTT pressed        */
    int16_t   rssi;           /**< dBm on the channel                  */
    uint8_t   losses;         /**< sync losses since the last step     */
}
roamInput_t;

/** Defaults: 30 s, -110 dBm 3 s, quiet 2 s, 3 losses in 10 s, 6 dB. */
void roam_fsm_defaults(roamCfg_t *cfg);

/**
 * Start roaming on a list of channels.
 *
 * @param n: number of channels, 2 or more to roam.
 * @param cur: the channel tuned now.
 * @param probe_now: take the strongest at once (a bank selected).
 * @return ROAM_ACT_PROBE when a probe must start now.
 */
roamAction_t roam_fsm_start(roamFsm_t *f, const roamCfg_t *cfg, uint8_t n,
                            uint8_t cur, bool probe_now, long long now);

/** Stop roaming. */
void roam_fsm_stop(roamFsm_t *f);

/**
 * One tick.
 *
 * @return ROAM_ACT_PROBE to read the channels (phase is then PROBE),
 * ROAM_ACT_ABORT when a running probe must stop (PTT).
 */
roamAction_t roam_fsm_step(roamFsm_t *f, const roamInput_t *in);

/**
 * End of a probe: the channel to listen to.
 *
 * @param dbm: reading of each channel, n entries.
 * @return the channel to tune, cur when it stays.
 */
uint8_t roam_fsm_pick(roamFsm_t *f, const int16_t *dbm, long long now);

/** A probe left without readings: stay on the channel. */
void roam_fsm_abort(roamFsm_t *f, long long now);

#ifdef __cplusplus
}
#endif

#endif /* ROAM_FSM_H */
