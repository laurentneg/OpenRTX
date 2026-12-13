/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MEM_STEP_H
#define MEM_STEP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * \brief The next memory channel there is, over empty slots.
 *
 * @param cur: position now (of the codeplug, or of the bank).
 * @param dir: +1 up, -1 down.
 * @param n: positions there are (0 to n - 1).
 * @param used: whether a position holds a channel the radio loads.
 * @param ctx: passed to used.
 * @return the next used position, wrapping past either end (cur itself
 * when it is the only one), or -1 when none is used.
 */
int32_t mem_step(uint16_t cur, int dir, uint16_t n,
                 bool (*used)(uint16_t pos, void *ctx), void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* MEM_STEP_H */
