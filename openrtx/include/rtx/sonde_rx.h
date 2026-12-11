/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SONDE_RX_H
#define SONDE_RX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "rtx/rtx.h"
#include "protocols/sonde/sonde_info.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Radiosonde receive (OPMODE_SONDE): the flat discriminator at 48 kHz into
 * the M20 decoder. Receive only, no audio. Each decoded frame is kept for
 * the UI and, when the serial output is on and the frame has a position,
 * sent as the 29-byte frame of the UV-K5 sonde overlays (sonde_frame.h).
 */

/** A copy of the last decoded sonde, for the UI. */
typedef struct {
    sonde_info_t info; /**< Last frame                              */
    uint32_t frames;   /**< Frames decoded since the mode started   */
    uint32_t sent;     /**< Frames sent on the serial output        */
    long long last;    /**< getTick() of the last frame, 0 for none */
} sondeStatus_t;

/**
 * \brief Arm the receiver; the first update opens the audio stream.
 */
void sonde_rx_begin(void);

/**
 * \brief Release the audio stream and the receiver.
 */
void sonde_rx_end(void);

/**
 * \brief Receive and decode one block of samples.
 */
void sonde_rx_update(rtxStatus_t *status);

/**
 * @return true for a few seconds after a decoded frame.
 */
bool sonde_rx_active(void);

/**
 * \brief Copy of the decoder state for the UI.
 */
void sonde_rx_get(sondeStatus_t *out);

/**
 * \brief Clear the decoded sonde and the counters.
 */
void sonde_rx_clear(void);

/**
 * \brief Serial output of the position frames, off at power on.
 */
void sonde_rx_setSerial(bool on);
bool sonde_rx_serial(void);

/**
 * \brief Write a position frame on the serial link of the radio. Weak,
 * does nothing: a target with a serial link provides it.
 */
void sonde_serial_write(const uint8_t *buf, size_t len);

/**
 * \brief Give the serial link to the position frames (open) or back to
 * its usual use. Called from the RTX thread when the serial output is
 * switched while the mode runs, and closed when the mode stops. Weak,
 * does nothing.
 */
void sonde_serial_open(bool open);

#ifdef __cplusplus
}
#endif

#endif /* SONDE_RX_H */
