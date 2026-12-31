/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mic_agc.h"

void mic_agc_init(micAgc_t *agc)
{
    agc->gain_q8 = MIC_AGC_START_Q8;
}

/* Peaks above the knee bent towards full scale, never past it */
static int16_t soft_limit(int32_t v)
{
    int32_t a = v < 0 ? -v : v;

    if (a > MIC_AGC_KNEE) {
        const int32_t room = 32767 - MIC_AGC_KNEE;
        int32_t over = a - MIC_AGC_KNEE;

        a = MIC_AGC_KNEE + (int32_t) (((int64_t) over * room) /
                                      (over + room));
    }
    return (int16_t) (v < 0 ? -a : a);
}

void mic_agc_process(micAgc_t *agc, int16_t *pcm, size_t n)
{
    mic_agc_process_speech(agc, pcm, n, true);
}

void mic_agc_process_speech(micAgc_t *agc, int16_t *pcm, size_t n,
                            bool speech)
{
    static const micAgcLimits_t limits = {
        .target = MIC_AGC_TARGET,
        .gate = MIC_AGC_GATE,
        .min_q8 = MIC_AGC_MIN_Q8,
        .max_q8 = MIC_AGC_MAX_Q8,
    };

    mic_agc_process_limits(agc, &limits, pcm, n, speech);
}

void mic_agc_process_limits(micAgc_t *agc, const micAgcLimits_t *limits,
                            int16_t *pcm, size_t n, bool speech)
{
    int32_t peak = 0;
    int32_t old = agc->gain_q8;
    int32_t gain = old;
    size_t i;

    if (n == 0)
        return;
    for (i = 0; i < n; i++) {
        int32_t a = pcm[i] < 0 ? -(int32_t) pcm[i] : pcm[i];

        if (a > peak)
            peak = a;
    }
    if (peak > 0) {
        /* The gain that puts this frame's peak on the target */
        int32_t fit = (int32_t) (((int64_t) limits->target << 8) / peak);

        if (((int64_t) peak * gain) >> 8 > limits->target) {
            gain = fit;                         /* louder: at once */
        } else if (speech && peak >= limits->gate) {
            gain += gain / 43 + 1;              /* +0.2 dB a 20 ms frame */
            if (gain > fit)
                gain = fit;
        }
    }
    if (gain < limits->min_q8)
        gain = limits->min_q8;
    if (gain > limits->max_q8)
        gain = limits->max_q8;
    agc->gain_q8 = gain;

    /*
     * Down at once (the frame's peak lands on the target), up across
     * the frame from the old gain to the new one: no step.
     */
    if (gain < old)
        old = gain;
    for (i = 0; i < n; i++) {
        int32_t g = old + (int32_t) (((int64_t) (gain - old) *
                                      (int64_t) (i + 1)) / (int64_t) n);

        pcm[i] = soft_limit((int32_t) (((int64_t) pcm[i] * g) >> 8));
    }
}
