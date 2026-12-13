/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stddef.h>
#include "core/mem_step.h"

int32_t mem_step(uint16_t cur, int dir, uint16_t n,
                 bool (*used)(uint16_t pos, void *ctx), void *ctx)
{
    uint32_t step;

    if (n == 0 || used == NULL)
        return -1;
    if (cur >= n)
        cur = (dir > 0) ? (uint16_t)(n - 1) : 0;
    /* Down is n - 1 steps up */
    step = (dir > 0) ? 1u : (uint32_t)(n - 1);
    for (uint32_t k = 1; k <= n; k++)
    {
        uint16_t pos = (uint16_t)((cur + k * step) % n);

        if (used(pos, ctx))
            return pos;
    }
    return -1;
}
