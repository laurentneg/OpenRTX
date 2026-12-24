/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_TX_POWER_H
#define C62_TX_POWER_H

#include <stdint.h>

/**
 * \brief Duty cycle of the PWM that drives the C62 PA power control (APC).
 *
 * Crude quadratic mapping, never measured: it should be a table, by
 * frequency and battery voltage. Limited to 60 % for safety, reached at
 * 3.9 W: every power above gives the same output. A power above 5 W
 * counts as 5 W (its square no longer fits 32 bits from 6.6 W).
 *
 * @param mw: channel power, mW.
 * @return duty cycle, 0 to 60 %.
 */
static inline uint8_t c62_apcDuty(uint32_t mw)
{
    uint32_t duty;

    if (mw > 5000u)
        mw = 5000u;
    duty = mw * mw / (5000u * 5000u / 100u);
    return (uint8_t) (duty > 60u ? 60u : duty);
}

#endif /* C62_TX_POWER_H */
