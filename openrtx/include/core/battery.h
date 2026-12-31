/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BATTERY_H
#define BATTERY_H

#include <stdint.h>

/**
 * This function computes the battery's state of charge given its current voltage.
 * @param vbat: battery voltage in millivolt.
 * @return state of charge percentage, from 0% to 100%.
 */
uint8_t battery_getCharge(uint16_t vbat);

/**
 * Low-pass filter of the battery voltage, a fiftieth of the way per call.
 * @param acc: filter memory in 1/256 mV, set to vbat * 256 to start from a
 * first reading.
 * @param vbat: new reading in millivolt.
 * @return filtered voltage in millivolt.
 */
uint16_t battery_filter(uint32_t *acc, uint16_t vbat);

#ifdef __cplusplus
} // extern "C"
#endif

#endif /* BATTERY_H */
