/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MIC_AGC_H
#define MIC_AGC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Microphone level for the digital voice encoders (8 kHz PCM, any frame
 * length). Speech peaks are brought to about -3 dBFS: the gain drops at
 * once on a louder frame and rises slowly (10 dB/s) while someone speaks,
 * between 0.25x and 16x (-12 to +24 dB); it holds below the speech gate,
 * so pauses and background noise are not pumped up. A soft limiter above
 * 24000 keeps any peak from clipping. The gain is kept from one over to
 * the next.
 */

#define MIC_AGC_TARGET   23197    /* -3 dBFS */
#define MIC_AGC_KNEE     24000
#define MIC_AGC_GATE     600      /* input peak, about -35 dBFS */
#define MIC_AGC_MIN_Q8   64       /* -12 dB */
#define MIC_AGC_MAX_Q8   4096     /* +24 dB */
#define MIC_AGC_START_Q8 512      /* +6 dB */

typedef struct {
    int32_t gain_q8;
} micAgc_t;

/**
 * \brief Gain back to its start value.
 *
 * @param agc: state.
 */
void mic_agc_init(micAgc_t *agc);

/**
 * \brief Bring one frame of microphone samples to the speech level, in
 * place.
 *
 * @param agc: state.
 * @param pcm: samples.
 * @param n: number of samples.
 */
void mic_agc_process(micAgc_t *agc, int16_t *pcm, size_t n);

/**
 * \brief As mic_agc_process(), aiming the speech peaks at another level
 * than MIC_AGC_TARGET (the microphone gain of the settings, see
 * core/mic_gain.h). A target above full scale is bent by the limiter.
 *
 * @param agc: state.
 * @param pcm: samples.
 * @param n: number of samples.
 * @param target: speech peak aimed at.
 */
void mic_agc_process_target(micAgc_t *agc, int16_t *pcm, size_t n,
                            int32_t target);

#ifdef __cplusplus
}
#endif

#endif /* MIC_AGC_H */
