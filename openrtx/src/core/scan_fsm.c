/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan_fsm.h"
#include <string.h>

static uint16_t wrap(const scanFsm_t *f, uint32_t entry)
{
    return (uint16_t)(f->total ? entry % f->total : 0);
}

bool scan_fsm_skipped(const scanFsm_t *f, uint16_t entry)
{
    if (entry >= SCAN_LIST_MAX)
        return false;
    return (f->skip[entry / 8] & (1u << (entry % 8))) != 0;
}

scanAction_t scan_fsm_start(scanFsm_t *f, uint16_t total, uint16_t first,
                            uint32_t resume_ms, bool carrier_only,
                            long long now)
{
    memset(f, 0, sizeof(*f));
    if (total == 0)
        return SCAN_ACT_NONE;
    if (total > SCAN_LIST_MAX)
        total = SCAN_LIST_MAX;
    f->total = total;
    f->next = wrap(f, first);
    f->resume_ms = resume_ms;
    f->carrier_only = carrier_only;
    f->since = now;
    f->quiet_since = now;
    f->phase = SCAN_SWEEP;
    return SCAN_ACT_SWEEP;
}

static scanAction_t sweep_on(scanFsm_t *f)
{
    f->phase = SCAN_SWEEP;
    return SCAN_ACT_SWEEP;
}

static scanAction_t pause_home(scanFsm_t *f, long long now)
{
    f->phase = SCAN_PAUSE;
    f->quiet_since = now;
    return SCAN_ACT_HOME;
}

scanAction_t scan_fsm_step(scanFsm_t *f, const scanInput_t *in)
{
    switch (f->phase)
    {
        case SCAN_SWEEP:
            /* Never transmit on a frequency going by: back home. */
            if (in->ptt)
                return pause_home(f, in->now);
            if (!in->batch_done)
                return SCAN_ACT_NONE;
            if (in->hit >= 0)
            {
                f->cur = wrap(f, (uint32_t)in->hit);
                f->next = wrap(f, (uint32_t)f->cur + 1);
                f->since = in->now;
                f->quiet_since = in->now;
                f->phase = f->carrier_only ? SCAN_HOLD : SCAN_CONFIRM;
                return SCAN_ACT_LISTEN;
            }
            f->next = wrap(f, (uint32_t)f->next + in->batch_len);
            return SCAN_ACT_SWEEP;

        case SCAN_CONFIRM:
            if (in->ptt)
                return pause_home(f, in->now);
            if (in->active)
            {
                f->phase = SCAN_HOLD;
                f->quiet_since = in->now;
                return SCAN_ACT_NONE;
            }
            if (in->now - f->since >= (long long)f->confirm_ms)
                return sweep_on(f);
            return SCAN_ACT_NONE;

        case SCAN_HOLD:
            /* Talking back on the held channel keeps it. */
            if (in->ptt || in->active)
            {
                f->quiet_since = in->now;
                return SCAN_ACT_NONE;
            }
            if (f->resume_ms == 0)
                return SCAN_ACT_NONE;
            if (in->now - f->quiet_since >= (long long)f->resume_ms)
                return sweep_on(f);
            return SCAN_ACT_NONE;

        case SCAN_PAUSE:
            if (in->ptt)
            {
                f->quiet_since = in->now;
                return SCAN_ACT_NONE;
            }
            if (f->resume_ms == 0)
                return SCAN_ACT_NONE;
            if (in->now - f->quiet_since >= (long long)f->resume_ms)
                return sweep_on(f);
            return SCAN_ACT_NONE;

        case SCAN_OFF:
        default:
            return SCAN_ACT_NONE;
    }
}

scanAction_t scan_fsm_next(scanFsm_t *f, bool exclude)
{
    if (f->phase != SCAN_HOLD && f->phase != SCAN_CONFIRM &&
        f->phase != SCAN_PAUSE)
        return SCAN_ACT_NONE;
    if (exclude && f->phase != SCAN_PAUSE && f->cur < SCAN_LIST_MAX)
        f->skip[f->cur / 8] |= (uint8_t)(1u << (f->cur % 8));
    return sweep_on(f);
}

int scan_fsm_pick(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                  uint16_t first, int16_t threshold)
{
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t entry = wrap(f, (uint32_t)first + i);

        if (scan_fsm_skipped(f, entry))
            continue;
        if (dbm[i] > threshold)
            return entry;
    }
    return -1;
}
