/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_AUTO_H
#define DV_AUTO_H

#include <stdint.h>
#include "core/cps.h"

#ifdef __cplusplus
extern "C" {
#endif

/** What the Auto mode is receiving, for the display. */
enum dv_auto_heard
{
    DV_HEARD_NONE = 0,
    DV_HEARD_FM,
    DV_HEARD_DSTAR,
    DV_HEARD_NXDN,
    DV_HEARD_YSF,
    DV_HEARD_DMR,
    DV_HEARD_M17,    /* handed to the M17 receiver (rtx_autoM17()) */
    DV_HEARD_P25     /* handed to the P25 receiver (rtx_autoP25()) */
};

/**
 * \brief What the Auto mode receives now.
 *
 * @return one of enum dv_auto_heard.
 */
int dv_link_auto_heard(void);

/**
 * What the Auto mode last detected on its frequency, with what is
 * needed to answer: kept until another mode is heard or the frequency
 * changes.
 */
typedef struct
{
    uint8_t  heard;      /* enum dv_auto_heard, NONE when nothing */
    uint32_t freq;       /* RX frequency it was heard on, Hz */
    uint8_t  nxdn_ran;
    uint16_t nxdn_dst;
    uint8_t  ysf_dgid;
    uint8_t  dmr_flags;  /* as channel nxdn_96 in DMR: CC, call, TS */
    uint32_t dmr_tg;     /* talkgroup, or the caller of a private call */
    char     dstar_rpt1[8];
    char     dstar_rpt2[8];
    char     m17_module;  /* M17 reflector module heard, 0 = none */
    uint16_t p25_nac;     /* P25 network access code heard */
}
dvAutoDet_t;

/**
 * \brief Copy what the Auto mode detected last.
 *
 * @return 0 when something was detected, -1 otherwise.
 */
int dv_link_auto_detected(dvAutoDet_t *det);

/**
 * \brief Turn an Auto channel into the mode detected on its frequency,
 * with the detected settings, to transmit or to save it.
 *
 * Other channels, or nothing detected on that frequency, are left as is.
 *
 * @return 1 when the channel was changed, 0 otherwise.
 */
int dv_link_auto_apply(channel_t *ch);

/**
 * \brief The M17 receiver, holding a call Auto handed to it, heard this
 * reflector module (from the LSF destination, or the extended callsign
 * data): PTT and saving the channel use it.
 *
 * @param module: module letter, 0 for none (#All).
 */
void dv_link_auto_m17_module(char module);

#ifdef __cplusplus
}
#endif

#endif /* DV_AUTO_H */
