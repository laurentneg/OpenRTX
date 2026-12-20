/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mic_gain.h"
#include "core/mic_agc.h"

/* 4096 x 10^(dB / 20), -6 to +6 dB */
static const int16_t gain_q12[] = {
    2053, 2303, 2584, 2900, 3254, 3651, MIC_GAIN_UNITY,
    4596, 5157, 5786, 6492, 7284, 8173,
};

/* MIC_AGC_TARGET x 10^(dB / 20), -6 to +6 dB */
static const int32_t agc_target[] = {
    11626, 13045, 14636, 16422, 18426, 20674, MIC_AGC_TARGET,
    26027, 29203, 32767, 36765, 41251, 46284,
};

_Static_assert(sizeof(gain_q12) / sizeof(gain_q12[0])
                   == MIC_GAIN_MAX_DB - MIC_GAIN_MIN_DB + 1,
               "one gain a dB");
_Static_assert(sizeof(agc_target) / sizeof(agc_target[0])
                   == MIC_GAIN_MAX_DB - MIC_GAIN_MIN_DB + 1,
               "one target a dB");

/* Read by the audio threads, written by the UI thread: one byte */
static volatile int8_t current_db;

static int valid(int8_t db)
{
    return db >= MIC_GAIN_MIN_DB && db <= MIC_GAIN_MAX_DB;
}

int8_t mic_gain_db(void)
{
    return current_db;
}

void mic_gain_set_db(int8_t db)
{
    current_db = valid(db) ? db : 0;
}

int32_t mic_gain_q12(int8_t db)
{
    if (!valid(db))
        return MIC_GAIN_UNITY;
    return gain_q12[db - MIC_GAIN_MIN_DB];
}

void mic_gain_apply(int16_t *pcm, size_t n, int8_t db)
{
    int32_t q = mic_gain_q12(db);
    size_t i;

    if (q == MIC_GAIN_UNITY)
        return;
    for (i = 0; i < n; i++)
        pcm[i] = mic_gain_sample(pcm[i], q);
}

int32_t mic_gain_agc_target(int8_t db)
{
    if (!valid(db))
        return MIC_AGC_TARGET;
    return agc_target[db - MIC_GAIN_MIN_DB];
}
