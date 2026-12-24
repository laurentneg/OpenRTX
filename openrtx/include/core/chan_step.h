/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CHAN_STEP_H
#define CHAN_STEP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief Next FM bandwidth of a channel, the ends joined.
 *
 * @param bw: BW_12_5, BW_25 or BW_6_25; any other value counts as BW_25.
 * @param dir: > 0 for the next wider one, else the next narrower one.
 * @param has625: true if the radio has the 6.25 kHz one.
 * @return the new bandwidth.
 */
uint8_t chanStep_bandwidth(uint8_t bw, int dir, bool has625);

/**
 * \brief Text of an FM bandwidth in kHz: "6.25", "12.5" or "25".
 *
 * @param bw: bandwidth; an unknown value counts as BW_25.
 */
const char *chanStep_bandwidthKhz(uint8_t bw);

/**
 * \brief Next TX power of a channel, the ends joined.
 *
 * A power that is not one of the levels (codeplug editors) goes to the
 * next level in the direction asked.
 *
 * @param mw: current power, mW.
 * @param dir: > 0 for the next higher level, else the next lower one.
 * @param all: true for every level the PA drive tells apart, false for
 * the four main ones (0.5, 1, 2.5 and 5 W).
 * @return the new power, mW.
 */
uint32_t chanStep_power(uint32_t mw, int dir, bool all);

#ifdef __cplusplus
}
#endif

#endif /* CHAN_STEP_H */
