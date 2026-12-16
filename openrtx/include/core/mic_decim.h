/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MIC_DECIM_H
#define MIC_DECIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Microphone decimator, 48 kHz to 8 kHz: a low-pass flat to 3300 Hz,
 * -61 dB from 4700 Hz, before keeping one sample in six. Taking every
 * sixth sample alone folds everything the microphone picks up from 4 to
 * 24 kHz (hiss, switching noise) into the speech band.
 */
#define MIC_DECIM_TAPS 96

struct micDecim {
    int16_t hist[2 * MIC_DECIM_TAPS]; /* each sample twice: one window */
    uint8_t pos;
};

/**
 * \brief Clear the decimator's history.
 *
 * @param d: the decimator.
 */
void micDecim_reset(struct micDecim *d);

/**
 * \brief Put one 48 kHz sample in.
 *
 * @param d: the decimator.
 * @param in: the sample.
 */
void micDecim_put(struct micDecim *d, int16_t in);

/**
 * \brief The low-passed sample at the last one put in, to be taken once
 * every six samples.
 *
 * @param d: the decimator.
 * @return the sample.
 */
int16_t micDecim_out(const struct micDecim *d);

/**
 * Transmit interpolator, 8 kHz to 48 kHz, with the same low-pass: the
 * codec used to play each 8 kHz sample six times, which left images of
 * the modulation at 8 kHz +- f only 7 dB down (5.6 kHz for a 2.4 kHz
 * tone) and a sin(x)/x droop in the band.
 */
#define TX_INTERP_TAPS (MIC_DECIM_TAPS / 6)

struct txInterp {
    int16_t hist[2 * TX_INTERP_TAPS]; /* each sample twice: one window */
    uint8_t pos;
};

/**
 * \brief Clear the interpolator's history.
 *
 * @param t: the interpolator.
 */
void txInterp_reset(struct txInterp *t);

/**
 * \brief Put one 8 kHz sample in.
 *
 * @param t: the interpolator.
 * @param in: the sample.
 */
void txInterp_put(struct txInterp *t, int16_t in);

/**
 * \brief One of the six 48 kHz samples after the last one put in.
 *
 * @param t: the interpolator.
 * @param phase: 0 to 5.
 * @return the sample.
 */
int16_t txInterp_out(const struct txInterp *t, unsigned phase);

#ifdef __cplusplus
}
#endif

#endif /* MIC_DECIM_H */
