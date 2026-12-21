/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MIC_GAIN_H
#define MIC_GAIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Microphone gains of the transmitter (Settings > Radio), in dB, 1 dB a
 * step. 0 dB is the level the radio always had and leaves every sample
 * as it was.
 *
 * - Mic Gain FM, MIC_GAIN_MIN_DB to MIC_GAIN_MAX_DB: the microphone
 *   straight to the BK4819 (FM), times the gain, saturating
 *   (mic_gain_apply()).
 * - Mic Gain Dig, MIC_GAIN_DIG_MIN_DB to MIC_GAIN_DIG_MAX_DB: every
 *   digital voice mode. After the automatic level of the AMBE/IMBE modes
 *   (core/mic_agc.c, speech peaks at -3 dBFS) and before Codec2 in M17,
 *   times the gain, then a soft limiter so louder speech is compressed,
 *   never clipped (mic_gain_apply_soft()). Moving the AGC's target instead
 *   was tried first: the AGC already near its +24 dB ceiling with a quiet
 *   microphone and the limiter took +6 dB down to about +1 dB at the
 *   encoder.
 */

#define MIC_GAIN_MIN_DB     (-6)
#define MIC_GAIN_MAX_DB     6
#define MIC_GAIN_DIG_MIN_DB (-12)
#define MIC_GAIN_DIG_MAX_DB 12
#define MIC_GAIN_UNITY      4096  /* Q12 */
#define MIC_GAIN_SOFT_KNEE  24000 /* soft limiter: linear below */

/**
 * \brief Mic Gain FM in use, as last set (0 dB until then).
 *
 * @return gain, dB.
 */
int8_t mic_gain_db(void);

/**
 * \brief Set Mic Gain FM; a value out of range counts as 0 dB.
 *
 * @param db: gain, dB.
 */
void mic_gain_set_db(int8_t db);

/**
 * \brief Mic Gain Dig in use, as last set (0 dB until then).
 *
 * @return gain, dB.
 */
int8_t mic_gain_dig_db(void);

/**
 * \brief Set Mic Gain Dig; a value out of range counts as 0 dB.
 *
 * @param db: gain, dB.
 */
void mic_gain_dig_set_db(int8_t db);

/**
 * \brief A gain as a Q12 factor (4096 = 0 dB), -12 to +12 dB; out of range
 * counts as 0 dB.
 *
 * @param db: gain, dB.
 * @return factor, Q12.
 */
int32_t mic_gain_q12(int8_t db);

/**
 * \brief One sample times a Q12 factor, held within the 16 bit range.
 *
 * @param s: sample.
 * @param q12: factor.
 * @return the sample with the gain.
 */
static inline int16_t mic_gain_sample(int16_t s, int32_t q12)
{
    int32_t v = (int32_t) (((int64_t) s * q12) >> 12);

    if (v > 32767)
        v = 32767;
    if (v < -32768)
        v = -32768;
    return (int16_t) v;
}

/**
 * \brief One sample times a Q12 factor, bent above MIC_GAIN_SOFT_KNEE
 * towards full scale, never past it.
 *
 * @param s: sample.
 * @param q12: factor.
 * @return the sample with the gain.
 */
int16_t mic_gain_sample_soft(int16_t s, int32_t q12);

/**
 * \brief Apply a gain to samples in place, saturating (FM); nothing changes
 * at 0 dB.
 *
 * @param pcm: samples.
 * @param n: number of samples.
 * @param db: gain, dB.
 */
void mic_gain_apply(int16_t *pcm, size_t n, int8_t db);

/**
 * \brief Apply a gain to samples in place, soft limited (digital modes);
 * nothing changes at 0 dB.
 *
 * @param pcm: samples.
 * @param n: number of samples.
 * @param db: gain, dB.
 */
void mic_gain_apply_soft(int16_t *pcm, size_t n, int8_t db);

#ifdef __cplusplus
}
#endif

#endif /* MIC_GAIN_H */
