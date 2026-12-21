/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mic_gain.h"

#define TABLE_MIN_DB (-12)
#define TABLE_MAX_DB 12

/* 4096 x 10^(dB / 20), -12 to +12 dB */
static const int16_t gain_q12[] = {
    1029, 1154, 1295,  1453,  1631,  1830,  2053,  2303,  2584,
    2900, 3254, 3651,  MIC_GAIN_UNITY,  4596,  5157,  5786,  6492,
    7284, 8173, 9170,  10289, 11544, 12953, 14533, 16306,
};

_Static_assert(sizeof(gain_q12) / sizeof(gain_q12[0])
                   == TABLE_MAX_DB - TABLE_MIN_DB + 1,
               "one gain a dB");
_Static_assert(MIC_GAIN_MIN_DB >= TABLE_MIN_DB
                   && MIC_GAIN_MAX_DB <= TABLE_MAX_DB
                   && MIC_GAIN_DIG_MIN_DB >= TABLE_MIN_DB
                   && MIC_GAIN_DIG_MAX_DB <= TABLE_MAX_DB,
               "gains within the table");

/* Read by the audio threads, written by the UI thread: one byte each */
static volatile int8_t fm_db;
static volatile int8_t dig_db;

int8_t mic_gain_db(void)
{
    return fm_db;
}

void mic_gain_set_db(int8_t db)
{
    fm_db = (db >= MIC_GAIN_MIN_DB && db <= MIC_GAIN_MAX_DB) ? db : 0;
}

int8_t mic_gain_dig_db(void)
{
    return dig_db;
}

void mic_gain_dig_set_db(int8_t db)
{
    dig_db = (db >= MIC_GAIN_DIG_MIN_DB && db <= MIC_GAIN_DIG_MAX_DB) ? db
                                                                      : 0;
}

int32_t mic_gain_q12(int8_t db)
{
    if (db < TABLE_MIN_DB || db > TABLE_MAX_DB)
        return MIC_GAIN_UNITY;
    return gain_q12[db - TABLE_MIN_DB];
}

int16_t mic_gain_sample_soft(int16_t s, int32_t q12)
{
    int32_t v = (int32_t) (((int64_t) s * q12) >> 12);
    int32_t a = v < 0 ? -v : v;

    if (a > MIC_GAIN_SOFT_KNEE) {
        const int32_t room = 32767 - MIC_GAIN_SOFT_KNEE;
        int32_t over = a - MIC_GAIN_SOFT_KNEE;

        a = MIC_GAIN_SOFT_KNEE
          + (int32_t) (((int64_t) over * room) / (over + room));
    }
    return (int16_t) (v < 0 ? -a : a);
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

void mic_gain_apply_soft(int16_t *pcm, size_t n, int8_t db)
{
    int32_t q = mic_gain_q12(db);
    size_t i;

    if (q == MIC_GAIN_UNITY)
        return;
    for (i = 0; i < n; i++)
        pcm[i] = mic_gain_sample_soft(pcm[i], q);
}
