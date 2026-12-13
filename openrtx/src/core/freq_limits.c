/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/freq_limits.h"

#define AIR_LO 118000000u
#define AIR_HI 137000000u
#define NARROW_VHF_LO 118000000u
#define NARROW_VHF_HI 174000000u
#define NARROW_UHF_LO 400000000u
#define NARROW_UHF_HI 480000000u
#define WIDE_LO 18000000u
#define WIDE_MID_HI 620000000u
#define WIDE_UHF_LO 840000000u
#define WIDE_UHF_HI 1300000000u
#define TX_VHF_LO 136000000u
#define TX_VHF_HI 174000000u
#define TX_UHF_LO 400000000u
#define TX_UHF_HI 480000000u

bool freq_rx_allowed(freq_t freq, bool extended)
{
    if (extended) {
        if (freq >= WIDE_LO && freq <= WIDE_MID_HI)
            return true;
        if (freq >= WIDE_UHF_LO && freq <= WIDE_UHF_HI)
            return true;
        return false;
    }

    if (freq >= NARROW_VHF_LO && freq <= NARROW_VHF_HI)
        return true;
    if (freq >= NARROW_UHF_LO && freq <= NARROW_UHF_HI)
        return true;
    return false;
}

freq_t freq_rx_step(freq_t freq, int32_t delta, bool extended)
{
    int64_t next = (int64_t)freq + (int64_t)delta;

    if (next < 0)
        next = 0;
    if (next > 0xffffffffLL)
        next = 0xffffffffLL;

    /*
     * A normal step that would land in the synthesizer gap is sent
     * to the other edge. A step that clears the gap entirely is kept.
     */
    if (extended && delta > 0 && freq <= WIDE_MID_HI
        && next > (int64_t)WIDE_MID_HI && next < (int64_t)WIDE_UHF_LO)
        next = WIDE_UHF_LO;
    if (extended && delta < 0 && freq >= WIDE_UHF_LO
        && next < (int64_t)WIDE_UHF_LO && next > (int64_t)WIDE_MID_HI)
        next = WIDE_MID_HI;

    return (freq_t)next;
}

bool freq_tx_allowed(freq_t freq)
{
    if (freq >= TX_VHF_LO && freq <= TX_VHF_HI)
        return true;
    if (freq >= TX_UHF_LO && freq <= TX_UHF_HI)
        return true;
    return false;
}

bool freq_tx_permitted(freq_t freq, bool am)
{
    if (am)
        return false;
    return freq_tx_allowed(freq);
}

bool freq_mode_tx_allowed(uint8_t mode)
{
    /*
     * TETRA = 4, AM = 5, USB = 9, LSB = 10, P25 = 15. Numeric values so
     * this file does not pull in the whole RTX header.
     */
    if (mode == 4 || mode == 5 || mode == 9 || mode == 10)
        return false;
#ifndef CONFIG_P25_TX
    /* P25 is received only without its transmitter */
    if (mode == 15)
        return false;
#endif
    return true;
}

bool freq_is_airband(freq_t freq)
{
    return freq >= AIR_LO && freq < AIR_HI;
}

uint8_t freq_entry_digits(bool extended)
{
    return extended ? 8u : 7u;
}
