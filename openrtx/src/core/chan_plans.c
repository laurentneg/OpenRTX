/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/chan_plans.h"

/*
 * Maritime VHF (ITU-R M.1084, RR Appendix 18): ship transmit frequency
 * 156.000 MHz + 50 kHz x n for channels 1 to 28, 156.025 MHz +
 * 50 kHz x (n - 60) for 60 to 88. Duplex channels are heard on the coast
 * station's frequency, 4.6 MHz above.
 */
#define MARINE_DUPLEX 4600000u

static bool marineDuplex(uint16_t n)
{
    return (n >= 1 && n <= 5) || n == 7 || (n >= 18 && n <= 28) ||
           (n >= 60 && n <= 66) || (n >= 78 && n <= 86);
}

static freq_t marineFreq(uint16_t n)
{
    freq_t f;

    if (n >= 1 && n <= 28)
        f = 156000000u + 50000u * n;
    else if (n >= 60 && n <= 88)
        f = 156025000u + 50000u * (n - 60u);
    else
        return 0;
    return marineDuplex(n) ? f + MARINE_DUPLEX : f;
}

/* CB, CEPT channels 1 to 40, in kHz above 26 MHz (23 sits below 24) */
static const uint16_t CB_KHZ[40] = {
    965,  975,  985,  1005, 1015, 1025, 1035, 1055, 1065, 1075,
    1085, 1105, 1115, 1125, 1135, 1155, 1165, 1175, 1185, 1205,
    1215, 1225, 1255, 1235, 1245, 1265, 1275, 1285, 1295, 1305,
    1315, 1325, 1335, 1345, 1355, 1365, 1375, 1385, 1395, 1405
};

const char *chanPlan_name(uint8_t plan)
{
    switch (plan) {
        case CHPLAN_MARINE:
            return "Marine";
        case CHPLAN_PMR446:
            return "PMR446";
        case CHPLAN_CB:
            return "CB";
        default:
            return "Off";
    }
}

freq_t chanPlan_freq(uint8_t plan, uint16_t chan)
{
    switch (plan) {
        case CHPLAN_MARINE:
            return marineFreq(chan);
        case CHPLAN_PMR446:
            if (chan < 1 || chan > 16)
                return 0;
            return 446006250u + 12500u * (chan - 1u);
        case CHPLAN_CB:
            if (chan < 1 || chan > 40)
                return 0;
            return 26000000u + 1000u * CB_KHZ[chan - 1];
        default:
            return 0;
    }
}

static uint16_t lastChan(uint8_t plan)
{
    switch (plan) {
        case CHPLAN_MARINE:
            return 88;
        case CHPLAN_PMR446:
            return 16;
        case CHPLAN_CB:
            return 40;
        default:
            return 0;
    }
}

uint16_t chanPlan_first(uint8_t plan)
{
    return (lastChan(plan) != 0) ? 1 : 0;
}

uint16_t chanPlan_step(uint8_t plan, uint16_t chan, int dir)
{
    uint16_t lo = chanPlan_first(plan);
    uint16_t hi = lastChan(plan);
    int step = (dir < 0) ? -1 : 1;
    int left = (dir < 0) ? -dir : dir;
    int c = chan;

    if (hi == 0)
        return 0;
    if (chanPlan_freq(plan, chan) == 0)
        return lo;
    /* One existing channel at a time, round from one end to the other */
    while (left > 0) {
        do {
            c += step;
            if (c > hi)
                c = lo;
            if (c < lo)
                c = hi;
        } while (chanPlan_freq(plan, (uint16_t)c) == 0);
        left--;
    }
    return (uint16_t)c;
}

bool chanPlan_fromFreq(uint8_t plan, freq_t freq, uint16_t *chan)
{
    uint16_t hi = lastChan(plan);

    for (uint16_t c = chanPlan_first(plan); c != 0 && c <= hi; c++) {
        if (chanPlan_freq(plan, c) == freq) {
            *chan = c;
            return true;
        }
    }
    return false;
}

uint16_t chanPlan_count(uint8_t plan)
{
    uint16_t hi = lastChan(plan);
    uint16_t n = 0;

    for (uint16_t c = chanPlan_first(plan); c != 0 && c <= hi; c++) {
        if (chanPlan_freq(plan, c) != 0)
            n++;
    }
    return n;
}

uint16_t chanPlan_at(uint8_t plan, uint16_t idx)
{
    uint16_t hi = lastChan(plan);

    for (uint16_t c = chanPlan_first(plan); c != 0 && c <= hi; c++) {
        if (chanPlan_freq(plan, c) == 0)
            continue;
        if (idx == 0)
            return c;
        idx--;
    }
    return 0;
}

bool chanPlan_index(uint8_t plan, uint16_t chan, uint16_t *idx)
{
    uint16_t hi = lastChan(plan);
    uint16_t n = 0;

    if (chanPlan_freq(plan, chan) == 0)
        return false;
    for (uint16_t c = chanPlan_first(plan); c != 0 && c < chan && c <= hi;
         c++) {
        if (chanPlan_freq(plan, c) != 0)
            n++;
    }
    *idx = n;
    return true;
}

uint8_t chanPlan_bandwidth(uint8_t plan)
{
    /* Marine is 25 kHz FM (+-5 kHz); PMR446 and CB 12.5 kHz (+-2.5) */
    return (plan == CHPLAN_MARINE) ? 1 : 0;
}

bool chanPlan_extended(uint8_t plan)
{
    return plan == CHPLAN_CB;
}
