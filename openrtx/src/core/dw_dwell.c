/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/dw_dwell.h"

bool dw_dwell_leave(const dwDwell_t *d)
{
    long long here = d->now - d->arrived;

    /* A call heard: the setting's time after it, for the answer. */
    if (d->heard != 0)
        return (d->now - d->heard) >= (long long)d->timeout_ms;

    /* Nothing but noise: no squelch nor sync to wait for. */
    if (d->quiet)
        return true;

    if (here < DW_SETTLE_MS)
        return false;

    if (!d->sync_mode)
        return here >= (long long)d->listen_ms;

    /* Locked: the time the mode takes to name its call, no more. */
    if (d->lock_since != 0)
        return (d->now - d->lock_since) >= (long long)d->confirm_ms;

    /* No sync yet: waited for until the setting's time. */
    return here >= (long long)d->timeout_ms;
}

dwCarrier_t dw_carrier(const int16_t *dbm, uint8_t n, long long age_ms,
                       int16_t threshold, uint32_t window_ms)
{
    uint8_t above = 0;

    for (uint8_t i = 0; i < n; i++)
    {
        if (dbm[i] > threshold)
            above++;
    }
    if (above >= 2)
        return DW_CARRIER_PRESENT;
    if (n < DW_CARRIER_MIN_READINGS || age_ms < (long long)window_ms)
        return DW_CARRIER_UNKNOWN;
    if (above == 0)
        return DW_CARRIER_NONE;
    /* One reading above: a spike, or a burst whose next one is due. */
    if (age_ms < 2 * (long long)window_ms)
        return DW_CARRIER_UNKNOWN;
    return DW_CARRIER_NONE;
}

void dw_floor_update(int16_t *floor_dbm, bool *known, int16_t lowest,
                     bool empty)
{
    if (*known && lowest < *floor_dbm)
    {
        *floor_dbm = lowest;
        return;
    }
    if (!empty || lowest > DW_FLOOR_MAX_DBM)
        return;
    if (!*known)
    {
        *floor_dbm = lowest;
        *known = true;
        return;
    }
    if (lowest > *floor_dbm)
        *floor_dbm = (int16_t)(*floor_dbm + 1);
}

int16_t dw_dv_threshold(int16_t floor_dbm, bool known)
{
    int16_t t;

    if (!known)
        return DW_UNKNOWN_DBM;
    t = (int16_t)(floor_dbm + DW_FLOOR_MARGIN_DB);
    if (t < DW_LOWEST_DBM)
        t = DW_LOWEST_DBM;
    return t;
}
