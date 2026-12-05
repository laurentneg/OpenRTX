/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_LINK_H
#define DV_LINK_H

#include "rtx/rtx.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum dv_kind
{
    DV_KIND_DSTAR = 0,
    DV_KIND_NXDN,
    DV_KIND_DPMR
};

/**
 * \brief Drop receive state. sym_rate is 4800 bit/s for D-STAR and the
 * 4FSK symbol rate for NXDN and dPMR.
 */
void dv_link_reset(int kind, int sym_rate);

/**
 * \brief Feed discriminator samples. Updates dv_rx and dv_synced.
 */
void dv_link_rx(const int16_t *samples, size_t n, rtxStatus_t *status);

/**
 * \brief Build the next transmit chunk at 48 kHz.
 *
 * The first call of a PTT sends the header. Later calls send one voice
 * frame. mic is 8 kHz, or NULL for silence. Returns 0 when out is too
 * small or there is nothing to send.
 */
size_t dv_link_tx(const int16_t *mic, int16_t *out, size_t cap,
                  rtxStatus_t *status);

int dv_link_synced(void);

/**
 * \brief Take one decoded 20 ms PCM frame, if the vocoder produced one.
 *
 * @return 0 on success.
 */
int dv_link_take_pcm(int16_t *pcm);

#ifdef __cplusplus
}
#endif

#endif /* DV_LINK_H */
