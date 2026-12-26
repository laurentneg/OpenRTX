/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FREQ_STEP_H
#define FREQ_STEP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Frequency steps are whole Hz, except the airband one: 25/3 kHz. It is
 * written 8333 and the functions below count it as 25000/3 Hz, so that
 * three steps are exactly 25 kHz however many are made. Any other step
 * is taken as it is.
 */
#define FREQ_STEP_8K33 8333u

/* A frequency this close to an 8.33 kHz channel is on that channel. */
#define FREQ_STEP_8K33_TOL 1000

/**
 * Hz covered by a number of steps, to the nearest Hz.
 *
 * @param step: step, Hz.
 * @param n: number of steps, negative to go down.
 * @return the distance in Hz, of the sign of n.
 */
static inline int64_t freq_step_span(uint32_t step, int32_t n)
{
    int64_t a = (n < 0) ? -(int64_t)n : (int64_t)n;

    a = (step == FREQ_STEP_8K33) ? (a * 25000 + 1) / 3 : a * (int64_t)step;
    return (n < 0) ? -a : a;
}

/**
 * Number of whole steps that fit in a distance.
 *
 * @param step: step, Hz, not 0.
 * @param span: distance, Hz.
 * @return the largest n with freq_step_span(step, n) <= span.
 */
static inline uint32_t freq_step_fit(uint32_t step, uint32_t span)
{
    if (step == FREQ_STEP_8K33)
        return (uint32_t)(((uint64_t)span * 3u + 1u) / 25000u);
    return span / step;
}

/**
 * Express a move as a whole number of steps. The channels of the 8.33 kHz
 * step are rounded to 1 Hz, so a move may be 1 Hz off.
 *
 * @param step: step, Hz, not 0.
 * @param move: move, Hz, negative to go down.
 * @param n: number of steps, set when true is returned.
 * @return false when the move is not a whole number of steps.
 */
static inline bool freq_step_count(uint32_t step, int64_t move, int32_t *n)
{
    uint32_t tol = (step == FREQ_STEP_8K33) ? 1u : 0u;
    int64_t dist = (move < 0) ? -move : move;
    int64_t err;
    uint32_t k;

    if (dist > (int64_t)UINT32_MAX - 1)
        return false;
    k = freq_step_fit(step, (uint32_t)dist + tol);
    err = dist - freq_step_span(step, (int32_t)k);
    if (err > (int64_t)tol)
        return false;
    *n = (move < 0) ? -(int32_t)k : (int32_t)k;
    return true;
}

/**
 * Nearest multiple of a step.
 *
 * @param step: step, Hz, not 0.
 * @param freq: frequency, Hz.
 * @return the nearest frequency on the grid of that step.
 */
static inline uint32_t freq_step_snap(uint32_t step, uint32_t freq)
{
    uint64_t k;

    if (step == FREQ_STEP_8K33)
    {
        k = ((uint64_t)freq * 3u + 12500u) / 25000u;
        return (uint32_t)freq_step_span(step, (int32_t)k);
    }
    k = ((uint64_t)freq + step / 2u) / step;
    return (uint32_t)(k * step);
}

/**
 * Hz to add to a frequency to move it by one step. With the 8.33 kHz step
 * the result is always an airband channel: the next one when freq is on a
 * channel, else the nearest one in that direction.
 *
 * @param step: step, Hz, not 0.
 * @param freq: frequency, Hz.
 * @param dir: positive to go up, else down.
 * @return the change in Hz, negative to go down.
 */
static inline int32_t freq_step_delta(uint32_t step, uint32_t freq, int dir)
{
    int64_t snap;
    int64_t off;
    int32_t k;

    if (step != FREQ_STEP_8K33)
        return (dir > 0) ? (int32_t)step : -(int32_t)step;

    k = (int32_t)(((uint64_t)freq * 3u + 12500u) / 25000u);
    snap = freq_step_span(step, k);
    off = snap - (int64_t)freq;
    if ((dir > 0) ? (off <= FREQ_STEP_8K33_TOL)
                  : (off >= -FREQ_STEP_8K33_TOL))
        k += (dir > 0) ? 1 : -1;
    return (int32_t)(freq_step_span(step, k) - (int64_t)freq);
}

#ifdef __cplusplus
}
#endif

#endif /* FREQ_STEP_H */
