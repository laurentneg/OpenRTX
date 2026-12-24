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

uint16_t scan_fsm_entry(const scanFsm_t *f, uint16_t first, uint32_t k)
{
    if (f->total == 0)
        return 0;
    k %= f->total;
    if (f->down)
        return wrap(f, (uint32_t)first + f->total - k);
    return wrap(f, (uint32_t)first + k);
}

void scan_fsm_set_down(scanFsm_t *f, bool down)
{
    if (f->down != down)
    {
        /* The bar turns round where the sweep does. */
        f->bar = f->done;
        f->at_cur = false;
    }
    f->down = down;
}

uint16_t scan_fsm_bar(scanFsm_t *f, long long now)
{
    uint16_t at = f->at_cur ? f->cur : f->next;
    uint32_t lag;

    if (f->total == 0)
        return 0;
    if (f->phase == SCAN_HOLD || f->phase == SCAN_PAUSE)
    {
        f->bar = f->done;
        f->bar_since = now;
        return at;
    }

    /* A turn behind at most: a short list is swept many times meanwhile. */
    lag = f->done - f->bar;
    if (lag > f->total)
        f->bar += (lag - 1) - (lag - 1) % f->total;
    lag = f->done - f->bar;
    if (lag == 0 || now < f->bar_since)
        f->bar_since = now;
    else
    {
        uint64_t moves = (uint64_t)(now - f->bar_since) * f->total /
                         SCAN_BAR_TURN_MS;

        if (moves >= lag)
        {
            f->bar = f->done;
            f->bar_since = now;
        }
        else if (moves > 0)
        {
            f->bar += (uint32_t)moves;
            f->bar_since += (long long)(moves * SCAN_BAR_TURN_MS /
                                        f->total);
        }
        lag = f->done - f->bar;
    }
    /* lag entries before the last one decided. */
    return scan_fsm_entry(f, at, f->total - lag);
}

bool scan_fsm_skipped(const scanFsm_t *f, uint16_t entry)
{
    if (entry >= SCAN_LIST_MAX)
    {
        for (uint8_t i = 0; i < f->n_far; i++)
            if (f->skip_far[i] == entry)
                return true;
        return false;
    }
    return (f->skip[entry / 8] & (1u << (entry % 8))) != 0;
}

scanAction_t scan_fsm_start(scanFsm_t *f, uint16_t total, uint16_t first,
                            uint32_t resume_ms, bool carrier_only,
                            long long now)
{
    memset(f, 0, sizeof(*f));
    if (total == 0)
        return SCAN_ACT_NONE;
    f->total = total;
    f->next = wrap(f, first);
    f->resume_ms = resume_ms;
    f->carrier_only = carrier_only;
    f->since = now;
    f->quiet_since = now;
    f->bar_since = now;
    f->phase = SCAN_SWEEP;
    return SCAN_ACT_SWEEP;
}

/* The candidate is behind: the entries up to the next one are decided. */
static void leave_cur(scanFsm_t *f)
{
    if (f->at_cur)
        f->done++;
    f->at_cur = false;
}

static scanAction_t sweep_on(scanFsm_t *f)
{
    leave_cur(f);
    f->phase = SCAN_SWEEP;
    return SCAN_ACT_SWEEP;
}

static scanAction_t pause_home(scanFsm_t *f, long long now)
{
    leave_cur(f);
    f->phase = SCAN_PAUSE;
    f->quiet_since = now;
    f->listen_since = now;
    return SCAN_ACT_HOME;
}

void scan_fsm_set_dual(scanFsm_t *f, uint32_t watch_ms, uint32_t hold_ms)
{
    f->dual = true;
    f->watch_ms = watch_ms;
    f->watch_hold_ms = hold_ms;
}

static scanAction_t watch(scanFsm_t *f, long long now)
{
    f->watching = true;
    f->w_heard = false;
    f->watch_since = now;
    return SCAN_ACT_WATCH;
}

/* The other side has the receiver. */
static scanAction_t step_watching(scanFsm_t *f, const scanInput_t *in)
{
    if (in->ptt)
    {
        f->watching = false;
        /* Talking back on the held channel keeps it. */
        if (f->phase == SCAN_HOLD)
        {
            f->quiet_since = in->now;
            f->listen_since = in->now;
            return SCAN_ACT_UNWATCH;
        }
        return pause_home(f, in->now);
    }
    if (in->w_active)
    {
        f->w_heard = true;
        f->w_last = in->now;
        return SCAN_ACT_NONE;
    }
    if (in->now - f->watch_since < (long long)f->watch_ms)
        return SCAN_ACT_NONE;
    if (f->w_heard && in->now - f->w_last < (long long)f->watch_hold_ms)
        return SCAN_ACT_NONE;
    f->watching = false;
    f->listen_since = in->now;
    return SCAN_ACT_UNWATCH;
}

scanAction_t scan_fsm_step(scanFsm_t *f, const scanInput_t *in)
{
    if (f->phase != SCAN_OFF && f->dual && f->watching)
        return step_watching(f, in);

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
                f->done += f->down
                         ? wrap(f, (uint32_t)f->next + f->total - f->cur)
                         : wrap(f, (uint32_t)f->cur + f->total - f->next);
                f->at_cur = true;
                f->next = scan_fsm_entry(f, f->cur, 1);
                f->since = in->now;
                f->quiet_since = in->now;
                f->listen_since = in->now;
                f->phase = f->carrier_only ? SCAN_HOLD : SCAN_CONFIRM;
                return SCAN_ACT_LISTEN;
            }
            f->next = scan_fsm_entry(f, f->next, in->batch_len);
            f->done += in->batch_len;
            /* The other side is heard only when something is there. */
            if (f->dual && in->w_hit)
                return watch(f, in->now);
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
            if (f->resume_ms != 0 &&
                in->now - f->quiet_since >= (long long)f->resume_ms)
                return sweep_on(f);
            /* Quiet here: give the other side a look. */
            if (f->dual &&
                in->now - f->quiet_since >= (long long)f->watch_hold_ms &&
                in->now - f->listen_since >= (long long)f->watch_hold_ms)
                return watch(f, in->now);
            return SCAN_ACT_NONE;

        case SCAN_PAUSE:
            if (in->ptt)
            {
                f->quiet_since = in->now;
                return SCAN_ACT_NONE;
            }
            if (f->resume_ms != 0 &&
                in->now - f->quiet_since >= (long long)f->resume_ms)
                return sweep_on(f);
            if (f->dual &&
                in->now - f->quiet_since >= (long long)f->watch_hold_ms &&
                in->now - f->listen_since >= (long long)f->watch_hold_ms)
                return watch(f, in->now);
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
    f->watching = false;
    if (exclude && f->phase != SCAN_PAUSE)
    {
        if (f->cur < SCAN_LIST_MAX)
            f->skip[f->cur / 8] |= (uint8_t)(1u << (f->cur % 8));
        else if (f->n_far < SCAN_SKIP_FAR && !scan_fsm_skipped(f, f->cur))
            f->skip_far[f->n_far++] = f->cur;
    }
    return sweep_on(f);
}

int scan_fsm_pick_each(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                       uint16_t first, const int16_t *thr)
{
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t entry = scan_fsm_entry(f, first, i);

        if (scan_fsm_skipped(f, entry))
            continue;
        if (dbm[i] > thr[i])
            return entry;
    }
    return -1;
}

bool scan_fsm_floor(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                    uint16_t first, uint16_t min_n, int16_t *floor_dbm)
{
    int16_t v[64];
    uint16_t k = 0;

    for (uint16_t i = 0; i < n && k < 64; i++)
    {
        if (scan_fsm_skipped(f, scan_fsm_entry(f, first, i)))
            continue;
        /* Insertion sort: a batch is a few readings. */
        uint16_t j = k++;

        while (j > 0 && v[j - 1] > dbm[i])
        {
            v[j] = v[j - 1];
            j--;
        }
        v[j] = dbm[i];
    }
    if (k == 0 || k < min_n)
        return false;
    *floor_dbm = v[k / 4];
    return true;
}

int16_t scan_fsm_dv_threshold(int16_t fm, bool known, int16_t floor_dbm,
                              int16_t margin, int16_t lowest,
                              int16_t unknown)
{
    int16_t t;

    if (!known)
        return (fm < unknown) ? fm : unknown;
    t = (int16_t)(floor_dbm + margin);
    if (t < lowest)
        t = lowest;
    if (t > fm)
        t = fm;
    return t;
}

int scan_fsm_pick(const scanFsm_t *f, const int16_t *dbm, uint16_t n,
                  uint16_t first, int16_t threshold)
{
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t entry = scan_fsm_entry(f, first, i);

        if (scan_fsm_skipped(f, entry))
            continue;
        if (dbm[i] > threshold)
            return entry;
    }
    return -1;
}
