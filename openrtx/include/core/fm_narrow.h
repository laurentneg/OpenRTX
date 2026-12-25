/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FM_NARROW_H
#define FM_NARROW_H

#include <stdint.h>
#include "core/mic_gain.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Voice of FM at 6.25 kHz, on the 48 kHz samples between the codec and the
 * radio chip. Half the deviation of 12.5 kHz is half the audio at the
 * receiver.
 *
 * - Receive: 7 dB more, bent near full scale (fmNarrow_rx()). 6 dB for the
 *   deviation, the rest for the narrower filters.
 * - Transmit: a leveller (fmNarrow_tx()). It raises the quieter parts of
 *   speech towards the peaks, never the peaks, so the mean level goes up
 *   and the peak deviation does not. The peaks are measured on what makes
 *   the deviation: speech from 300 Hz to 2.5 kHz with pre-emphasis.
 */

#define FM_NARROW_RX_Q12 9170 /* 7 dB */
#define FM_NARROW_BLOCK  48   /* 1 ms at 48 kHz */
#define FM_NARROW_AHEAD  7    /* blocks the sound waits for its gain */

struct fmNarrowTx {
    int16_t delay[FM_NARROW_BLOCK * FM_NARROW_AHEAD];
    float want[FM_NARROW_AHEAD]; /* gain wished by each delayed block, dB */
    float sos[3][2];             /* side chain filters */
    float last;                  /* last sample before the pre-emphasis */
    float emph;                  /* pre-emphasised speech */
    float top;                   /* largest sample of this block */
    float env;                   /* envelope of the speech */
    float peak;                  /* peaks of this over */
    float db;                    /* gain reached, dB */
    float gain;                  /* the same as a factor, moving */
    float step;                  /* its change at each sample */
    uint16_t pos;                /* in delay */
    uint8_t slot;                /* in want */
};

/**
 * Start of an over: nothing kept of the one before.
 *
 * @param s: state.
 */
void fmNarrow_reset(struct fmNarrowTx *s);

/**
 * One microphone sample in, the one from FM_NARROW_AHEAD ms before out,
 * levelled.
 *
 * @param s: state.
 * @param in: sample at 48 kHz.
 * @return sample for the transmitter.
 */
int16_t fmNarrow_tx(struct fmNarrowTx *s, int16_t in);

/**
 * One received sample, as loud as at 12.5 kHz.
 *
 * @param in: sample.
 * @return sample for the speaker.
 */
static inline int16_t fmNarrow_rx(int16_t in)
{
    return mic_gain_sample_soft(in, FM_NARROW_RX_Q12);
}

#ifdef __cplusplus
}
#endif

#endif /* FM_NARROW_H */
