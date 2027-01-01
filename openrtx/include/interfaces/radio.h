/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef RADIO_H
#define RADIO_H

#include <stdbool.h>
#include <stdint.h>
#include "rtx/rtx.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * This file provides a common interface for the platform-dependent low-level
 * rtx driver. Top level application code normally does not have to call directly
 * the API functions provided here, since all the transceiver managment, comprised
 * the handling of digital protocols is done by the 'rtx' module.
 *
 * The radio functionalities are controlled by means of an rtxStatus_t data
 * structure containing all the parameters required to define a given operating
 * configuration for the RF stage such as TX and RX frequencies, ...
 * The data structure is internally accessed by each of the API functions and is
 * guaranteed that the access is performed in read only mode.
 */

/**
 * Initialise low-level radio transceiver.
 *
 * @param rtxState: pointer to an rtxStatus_t structure used to describe the
 * operating configuration of the radio module.
 */
void radio_init(const rtxStatus_t *rtxState);

/**
 * Shut down low-level radio transceiver.
 */
void radio_terminate();

/**
 * Set current operating mode.
 *
 * @param mode: new operating mode.
 */
void radio_setOpmode(const enum opmode mode);

/**
 * Check if digital squelch is opened, that is if a CTC/DCS code is being
 * detected.
 *
 * @return true if RX digital squelch is enabled and if the configured CTC/DCS
 * code is present alongside the carrier.
 */
bool radio_checkRxDigitalSquelch();

/**
 * Enable AF output towards the speakers.
 */
void radio_enableAfOutput();

/**
 * Disable AF output towards the speakers.
 */
void radio_disableAfOutput();

/**
 * Enable the RX stage.
 */
void radio_enableRx();

/**
 * Retune an RX stage already enabled by radio_enableRx() to another
 * frequency, as fast as the radio allows: only the synthesizer, for the
 * spectrum sweep. The frequency must already be in the rtxStatus_t
 * configuration (rxFrequency). Radios without a fast path return false
 * and the caller uses radio_enableRx().
 *
 * @return true if retuned; false if radio_enableRx() is needed.
 */
bool radio_tuneRxFast(void);

/**
 * Start the frequency counter of the radio chip: it finds the frequency of
 * a strong signal near by, whatever the receiver is tuned to. The receiver
 * must be on. It hears nothing until radio_freqCounterStop().
 *
 * @param uhf: true to count behind the UHF front end, false the VHF one.
 * @return false when the radio has no counter.
 */
bool radio_freqCounterStart(bool uhf);

/**
 * Result of the frequency counter. Without a strong signal it may be
 * anything: check the level on that frequency.
 *
 * @param freq: the frequency counted, in Hz.
 * @return false while the count is not over.
 */
bool radio_freqCounterRead(freq_t *freq);

/**
 * Stop the frequency counter. The receiver must then be tuned again with
 * radio_enableRx().
 */
void radio_freqCounterStop(void);

/**
 * Enable the TX stage.
 */
void radio_enableTx();

/**
 * Disable both the RX and TX stages, as long as transmission of CTC/DCS code
 * and digital squelch.
 */
void radio_disableRtx();

/**
 * Update configuration of the radio module to match the one currently described
 * by the rtxStatus_t configuration data structure.
 * This function has to be called whenever the configuration data structure has
 * been updated, to ensure all the operating parameters of the radio driver are
 * correctly configured.
 */
void radio_updateConfiguration();

/**
 * Set a fine offset of the receive frequency, added to the configured one,
 * for an automatic frequency correction. Applied at once when receiving.
 * Implemented only by radios with CONFIG_TETRA_AFC.
 *
 * @param hz: offset in Hz.
 */
void radio_setRxOffset(int32_t hz);

/**
 * Get the current RSSI level in dBm.
 *
 * @return RSSI level in dBm.
 */
rssi_t radio_getRssi();

/**
 * Slow AM gain step. Called from the analog operating mode while
 * receiving. Platforms without AM demodulation leave this empty.
 */
void radio_amAgcTick(void);

/**
 * Key the power amplifier in bursts while transmitting (TDMA): on for
 * len samples of the transmit stream every period samples, from sample
 * first, the stream counted from its first sample at its own rate. The
 * platform follows the stream to the air; period 0 leaves the amplifier
 * on. Platforms that cannot leave this empty, and radio_disableRtx()
 * ends it.
 *
 * @param first: stream sample where the amplifier first goes on.
 * @param len: samples it stays on.
 * @param period: samples from one start to the next, 0 to stop.
 * @param rate: the stream's sample rate, Hz.
 */
void radio_txGate(uint32_t first, uint32_t len, uint32_t period,
                  uint32_t rate);

/**
 * Get the current operating status of the radio module.
 *
 * @return current operating status.
 */
enum opstatus radio_getStatus();

#ifdef __cplusplus
}
#endif

#endif /* RADIO_H */
