/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef M17_LEVEL_H
#define M17_LEVEL_H

#include <stddef.h>
#include <stdint.h>
#include "core/mic_agc.h"
#include "core/mic_noise.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Voice level of M17, for radios that set CONFIG_M17_LEVEL. Codec2 carries
 * the level it is given: with a fixed microphone gain a quiet voice went out
 * quiet, and was played quiet, while the other digital modes level both
 * ends. Frames are of MIC_NOISE_FRAME samples.
 *
 * Transmit: speech peaks to MIC_AGC_TARGET, from the fixed gain the radio
 * had (base) up to four times it, then Mic Gain Dig. Sound between words
 * follows Mic Noise Red.
 *
 * Receive: speech peaks to M17_RX_TARGET, as the AMBE and IMBE modes
 * (protocols/mbe_codec.c).
 */

#define M17_RX_TARGET 10000 /* about -10 dBFS */

typedef struct {
    micAgc_t agc;
    micNoise_t noise;
    uint16_t base;
} m17TxLevel_t;

/**
 * \brief Start value of the transmit level.
 *
 * @param st: state.
 * @param base: gain the radio starts from, a factor.
 */
void m17_txLevel_init(m17TxLevel_t *st, uint16_t base);

/**
 * \brief One microphone frame to the level Codec2 gets, in place.
 *
 * @param st: state.
 * @param pcm: MIC_NOISE_FRAME samples, without DC.
 */
void m17_txLevel(m17TxLevel_t *st, int16_t *pcm);

/**
 * \brief Start value of the receive level.
 *
 * @param agc: state.
 */
void m17_rxLevel_init(micAgc_t *agc);

/**
 * \brief One decoded frame to the listening level, in place.
 *
 * @param agc: state.
 * @param pcm: samples.
 * @param n: number of samples.
 */
void m17_rxLevel(micAgc_t *agc, int16_t *pcm, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* M17_LEVEL_H */
