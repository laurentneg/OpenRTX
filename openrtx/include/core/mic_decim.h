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

#ifdef __cplusplus
}
#endif

#endif /* MIC_DECIM_H */
