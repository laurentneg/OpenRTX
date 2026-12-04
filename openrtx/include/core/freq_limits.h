/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FREQ_LIMITS_H
#define FREQ_LIMITS_H

#include "core/datatypes.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * RX is allowed on this frequency.
 * With extended false: 118–174 MHz and 400–480 MHz.
 * With extended true: 18–620 MHz and 840–1300 MHz.
 *
 * @param freq: frequency in Hz.
 * @param extended: wide RX unlocked.
 * @return true when the receiver may be tuned here.
 */
bool freq_rx_allowed(freq_t freq, bool extended);

/**
 * Advance a frequency by delta, skipping the 620–840 MHz gap when
 * extended RX is on. The result is not clamped to a band edge.
 *
 * @param freq: current frequency in Hz.
 * @param delta: step in Hz, negative to go down.
 * @param extended: wide RX unlocked.
 * @return the next frequency in Hz.
 */
freq_t freq_rx_step(freq_t freq, int32_t delta, bool extended);

/**
 * True for the amateur TX windows 136–174 MHz and 400–480 MHz.
 *
 * @param freq: frequency in Hz.
 * @return true when a carrier may be transmitted here.
 */
bool freq_tx_allowed(freq_t freq);

/**
 * TX is allowed for this frequency and modulation.
 * AM is never allowed to transmit.
 *
 * @param freq: frequency in Hz.
 * @param am: true when the channel is AM.
 * @return true when the PA may be keyed.
 */
bool freq_tx_permitted(freq_t freq, bool am);

/**
 * True when this operating mode may key the PA.
 * AM and TETRA are receive-only on the C62.
 *
 * @param mode: enum opmode value from the channel.
 * @return false for RX-only modes.
 */
bool freq_mode_tx_allowed(uint8_t mode);

/**
 * Civil airband used for the automatic AM switch: 118.000–136.999 MHz.
 *
 * @param freq: frequency in Hz.
 * @return true when freq is in that range.
 */
bool freq_is_airband(freq_t freq);

/**
 * Keypad digits for a frequency entry.
 * Seven digits cover up to 999.9999 MHz. Eight digits cover 1300 MHz.
 *
 * @param extended: wide RX unlocked.
 * @return 8 when extended, otherwise 7.
 */
uint8_t freq_entry_digits(bool extended);

#ifdef __cplusplus
}
#endif

#endif /* FREQ_LIMITS_H */
