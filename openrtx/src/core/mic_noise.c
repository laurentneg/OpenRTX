/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mic_noise.h"
#include <math.h>
#include <string.h>

#define VOICE_FALL_DB 0.04f /* the voice level forgets 2 dB a second */

/* Read by the audio thread, written by the UI thread */
static volatile bool noise_off;

bool mic_noise_on(void)
{
    return !noise_off;
}

void mic_noise_set_on(bool on)
{
    noise_off = !on;
}

void mic_noise_init(micNoise_t *st)
{
    memset(st, 0, sizeof(*st));
}

void mic_noise_begin(micNoise_t *st)
{
    memset(st->held, 0, sizeof(st->held));
    st->held_db = 0.0f;
    st->gain_db = 0.0f;
    st->hold = 0;
}

/* Level of a frame without its DC, dB over one step (0 at the least) */
static float level_db(const int16_t *pcm)
{
    int32_t sum = 0;
    int64_t sq = 0;
    float power;
    unsigned i;

    for (i = 0; i < MIC_NOISE_FRAME; i++) {
        sum += pcm[i];
        sq += (int32_t) pcm[i] * pcm[i];
    }
    power = ((float) sq - (float) sum * (float) sum / MIC_NOISE_FRAME)
          / MIC_NOISE_FRAME;
    return (power > 1.0f) ? 10.0f * log10f(power) : 0.0f;
}

/* The level under which a frame is background, dB */
static float threshold_db(micNoise_t *st, float level)
{
    float floor = level;
    float thr;
    unsigned i;

    if (st->count == 0 || level < st->low[st->block])
        st->low[st->block] = level;
    if (++st->count >= MIC_NOISE_BLOCK) {
        st->count = 0;
        st->block = (uint8_t) ((st->block + 1) % MIC_NOISE_BLOCKS);
    }
    for (i = 0; i < MIC_NOISE_BLOCKS; i++) {
        if (st->low[i] < floor)
            floor = st->low[i];
    }

    st->voice -= VOICE_FALL_DB;
    if (level > st->voice)
        st->voice = level;

    thr = floor + MIC_NOISE_ABOVE_DB;
    if (thr < st->voice - MIC_NOISE_UNDER_DB)
        thr = st->voice - MIC_NOISE_UNDER_DB;
    if (thr > st->voice - MIC_NOISE_ROOM_DB)
        thr = st->voice - MIC_NOISE_ROOM_DB;
    return thr;
}

bool mic_noise_process(micNoise_t *st, int16_t *pcm, float *from_db,
                       float *to_db)
{
    float level = level_db(pcm);
    float thr = threshold_db(st, level);
    bool speech = st->held_db > thr;
    bool loud = st->held_db > st->voice - MIC_NOISE_RISE_DB;
    unsigned i;

    /* Open for the frame out, and for the one after it */
    if (speech || level > thr)
        st->hold = MIC_NOISE_HOLD;
    *from_db = st->gain_db;
    if (st->hold > 0) {
        st->hold--;
        st->gain_db = 0.0f;
    } else if (st->gain_db > -MIC_NOISE_DEPTH_DB) {
        st->gain_db -= MIC_NOISE_FALL_DB;
    }
    *to_db = st->gain_db;

    for (i = 0; i < MIC_NOISE_FRAME; i++) {
        int16_t in = pcm[i];

        pcm[i] = st->held[i];
        st->held[i] = in;
    }
    st->held_db = level;
    return speech && loud;
}

void mic_noise_apply(int16_t *pcm, float from_db, float to_db)
{
    float gain, step;
    unsigned i;

    if (from_db >= 0.0f && to_db >= 0.0f)
        return;
    gain = powf(10.0f, from_db / 20.0f);
    step = (powf(10.0f, to_db / 20.0f) - gain) / MIC_NOISE_FRAME;
    for (i = 0; i < MIC_NOISE_FRAME; i++) {
        gain += step;
        pcm[i] = (int16_t) ((float) pcm[i] * gain);
    }
}
