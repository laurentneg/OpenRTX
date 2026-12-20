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
 * Microphone gain of the transmitter (Settings > Radio > Mic Gain), in dB
 * from MIC_GAIN_MIN_DB to MIC_GAIN_MAX_DB, 1 dB a step. 0 dB is the level
 * the radio always had, and leaves every sample as it was.
 *
 * How each mode uses it:
 * - FM and M17 take the microphone as it comes: the gain multiplies the
 *   samples (mic_gain_apply()), saturating at full scale.
 * - The digital voice modes with the automatic level (core/mic_agc.c)
 *   would undo a gain applied before it: the gain moves the level the
 *   AGC aims at instead (mic_gain_agc_target()). Above 0 dB the speech
 *   peaks go further into the AGC's soft limiter: louder, more compressed.
 */

#define MIC_GAIN_MIN_DB  (-6)
#define MIC_GAIN_MAX_DB  6
#define MIC_GAIN_UNITY   4096 /* Q12 */

/**
 * \brief The gain in use, as last set (0 dB until then).
 *
 * @return gain, dB.
 */
int8_t mic_gain_db(void);

/**
 * \brief Set the gain in use; a value out of range counts as 0 dB.
 *
 * @param db: gain, dB.
 */
void mic_gain_set_db(int8_t db);

/**
 * \brief A gain as a Q12 factor (4096 = 0 dB); out of range counts as 0 dB.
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
 * \brief Apply a gain to samples in place; nothing changes at 0 dB.
 *
 * @param pcm: samples.
 * @param n: number of samples.
 * @param db: gain, dB.
 */
void mic_gain_apply(int16_t *pcm, size_t n, int8_t db);

/**
 * \brief Speech peak the digital voice AGC aims at, moved by a gain:
 * MIC_AGC_TARGET (-3 dBFS) at 0 dB.
 *
 * @param db: gain, dB.
 * @return target peak (may exceed full scale, the AGC's limiter bends it).
 */
int32_t mic_gain_agc_target(int8_t db);

#ifdef __cplusplus
}
#endif

#endif /* MIC_GAIN_H */
