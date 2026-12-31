/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DV_IO_H
#define DV_IO_H

#include "rtx/dv_link.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief Arm one digital-voice mode. The first update() opens the receiver.
 */
void dv_io_begin(int kind);

/**
 * \brief Release the radio and the audio paths.
 */
void dv_io_end(void);

/**
 * \brief End the call under way as a PTT release would, the PTT still
 * held (a DMR repeater wake-up, before the call itself).
 */
void dv_io_close(void);

/**
 * \brief Receive, or transmit when a vocoder can encode.
 *
 * Without an encoder the PTT beeps and does not key the PA.
 */
void dv_io_update(rtxStatus_t *status);

/**
 * \brief True from PTT release until the end of the call is sent.
 *
 * The last voice, the silence and the end frames still go out: neither
 * the configuration nor the flash may be touched meanwhile.
 */
bool dv_io_ending(void);

/**
 * \brief True while a header or a voice frame is locked.
 */
bool dv_io_synced(void);

/**
 * \brief True while locked on a call the channel's filter takes.
 */
bool dv_io_wanted(void);

#ifdef __cplusplus
}
#endif

#endif /* DV_IO_H */
