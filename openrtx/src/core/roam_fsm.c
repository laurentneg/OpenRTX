/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/roam_fsm.h"
#include <string.h>

void roam_fsm_defaults(roamCfg_t *cfg)
{
    cfg->check_ms       = 30000;
    cfg->weak_dbm       = -110;
    cfg->weak_ms        = 3000;
    cfg->quiet_ms       = 2000;
    cfg->grace_ms       = 3000;
    cfg->retry_ms       = 5000;
    cfg->sync_losses    = 3;
    cfg->sync_window_ms = 10000;
    cfg->hyst_db        = 6;
    cfg->floor_dbm      = -125;
}

/* After a tune or a probe: the receiver starts again. */
static void retuned(roamFsm_t *f, long long now)
{
    f->tuned_at = now;
    f->weak_since = -1;
    f->loss_n = 0;
    f->phase = ROAM_LISTEN;
    f->why = ROAM_WHY_NONE;
}

roamAction_t roam_fsm_start(roamFsm_t *f, const roamCfg_t *cfg, uint8_t n,
                            uint8_t cur, bool probe_now, long long now)
{
    memset(f, 0, sizeof(*f));
    f->cfg = *cfg;
    f->n = n;
    f->cur = (cur < n) ? cur : 0;
    f->retry = cfg->retry_ms;
    f->last_probe = now;
    f->last_voice = now - (long long)cfg->quiet_ms;
    retuned(f, now);
    if (n < 2)
    {
        f->phase = ROAM_IDLE;
        return ROAM_ACT_NONE;
    }
    if (probe_now)
    {
        f->phase = ROAM_PROBE;
        f->why = ROAM_WHY_START;
        return ROAM_ACT_PROBE;
    }
    return ROAM_ACT_NONE;
}

void roam_fsm_stop(roamFsm_t *f)
{
    f->phase = ROAM_IDLE;
    f->why = ROAM_WHY_NONE;
}

static void add_losses(roamFsm_t *f, long long now, uint8_t k)
{
    while (k-- > 0)
    {
        if (f->loss_n == ROAM_LOSS_MAX)
        {
            memmove(&f->loss[0], &f->loss[1],
                    (ROAM_LOSS_MAX - 1) * sizeof(f->loss[0]));
            f->loss_n--;
        }
        f->loss[f->loss_n++] = now;
    }
}

static void prune_losses(roamFsm_t *f, long long now)
{
    uint8_t keep = 0;

    for (uint8_t i = 0; i < f->loss_n; i++)
        if (now - f->loss[i] < (long long)f->cfg.sync_window_ms)
            f->loss[keep++] = f->loss[i];
    f->loss_n = keep;
}

static roamAction_t probe(roamFsm_t *f, roamWhy_t why)
{
    f->phase = ROAM_PROBE;
    f->why = why;
    return ROAM_ACT_PROBE;
}

roamAction_t roam_fsm_step(roamFsm_t *f, const roamInput_t *in)
{
    long long now = in->now;
    bool settled;
    bool may_retry;

    switch (f->phase)
    {
        case ROAM_PROBE:
            /* Off the channel: only PTT can come, it wins. */
            if (in->ptt)
            {
                roam_fsm_abort(f, now);
                f->last_voice = now;
                return ROAM_ACT_ABORT;
            }
            return ROAM_ACT_NONE;
        case ROAM_LISTEN:
            break;
        default:
            return ROAM_ACT_NONE;
    }

    settled = (now - f->tuned_at) >= (long long)f->cfg.grace_ms;

    if (in->voice || in->ptt)
    {
        /* A call: never leave it, and judge nothing during it. */
        f->last_voice = now;
        f->weak_since = -1;
        return ROAM_ACT_NONE;
    }

    if (settled && in->losses > 0)
        add_losses(f, now, in->losses);
    prune_losses(f, now);

    if (settled && in->rssi < f->cfg.weak_dbm)
    {
        if (f->weak_since < 0)
            f->weak_since = now;
    }
    else
        f->weak_since = -1;

    if (!settled || (now - f->last_voice) < (long long)f->cfg.quiet_ms)
        return ROAM_ACT_NONE;

    may_retry = (now - f->last_probe) >= (long long)f->retry;
    if (may_retry && f->cfg.sync_losses > 0 &&
        f->loss_n >= f->cfg.sync_losses)
        return probe(f, ROAM_WHY_SYNC);
    if (may_retry && f->weak_since >= 0 &&
        (now - f->weak_since) >= (long long)f->cfg.weak_ms)
        return probe(f, ROAM_WHY_WEAK);
    if (f->cfg.check_ms != 0 &&
        (now - f->last_probe) >= (long long)f->cfg.check_ms)
        return probe(f, ROAM_WHY_PERIODIC);
    return ROAM_ACT_NONE;
}

uint8_t roam_fsm_pick(roamFsm_t *f, const int16_t *dbm, long long now)
{
    uint8_t best = f->cur;
    uint8_t to = f->cur;
    roamWhy_t why = f->why;

    if (f->phase != ROAM_PROBE)
        return f->cur;

    for (uint8_t i = 0; i < f->n; i++)
        if (dbm[i] > dbm[best])
            best = i;

    if (best != f->cur && dbm[best] > f->cfg.floor_dbm)
    {
        /* Bank just selected: the strongest, else a clear margin. */
        if (why == ROAM_WHY_START ||
            dbm[best] >= dbm[f->cur] + f->cfg.hyst_db)
            to = best;
    }

    f->probes++;
    f->last_probe = now;
    if (to != f->cur)
    {
        f->cur = to;
        f->moves++;
        f->retry = f->cfg.retry_ms;
    }
    else if (why == ROAM_WHY_WEAK || why == ROAM_WHY_SYNC)
    {
        /* Nothing better: ask again less often, up to the check. */
        uint32_t r = f->retry * 2;

        if (f->cfg.check_ms != 0 && r > f->cfg.check_ms)
            r = f->cfg.check_ms;
        f->retry = r;
    }
    retuned(f, now);
    return to;
}

void roam_fsm_abort(roamFsm_t *f, long long now)
{
    if (f->phase != ROAM_PROBE)
        return;
    /* Not counted as a probe: a new one may come at the next gap. */
    retuned(f, now);
}
