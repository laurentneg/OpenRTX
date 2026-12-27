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
