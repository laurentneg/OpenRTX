/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MIC_NOISE_H
#define MIC_NOISE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Background noise of the microphone, digital voice modes (Settings >
 * Radio > Mic Noise Red). Between words the sound around the radio is
 * turned down, softly (MIC_NOISE_DEPTH_DB at most, never muted), and the
 * automatic level (core/mic_agc.c) is told not to rise on it. Words are
 * left as they are: noise under them stays.
 *
 * A frame counts as background when it is close to the noise floor (the
 * quietest frames of the last seconds), or far under the voice. Until the
 * floor is known, a few seconds after power up, only the second applies.
 * The sound goes out one frame (20 ms) late, so that the gain is open
 * before a word begins.
 */

#define MIC_NOISE_FRAME    160    /* 20 ms at 8 kHz */
#define MIC_NOISE_DEPTH_DB 15.0f  /* most the background is turned down */
#define MIC_NOISE_ABOVE_DB 7.0f   /* over the floor: speech */
#define MIC_NOISE_UNDER_DB 20.0f  /* under the voice: background */
#define MIC_NOISE_ROOM_DB  12.0f  /* this close to the voice: speech */
#define MIC_NOISE_RISE_DB  15.0f  /* AGC may rise: this close to the voice */
#define MIC_NOISE_HOLD     15     /* frames kept open after speech */
#define MIC_NOISE_FALL_DB  1.0f   /* closing, dB a frame */
#define MIC_NOISE_BLOCKS   4      /* floor: the least of these ... */
#define MIC_NOISE_BLOCK    30     /* ... blocks of frames, 2.4 s */

typedef struct {
    int16_t held[MIC_NOISE_FRAME]; /* the frame not sent yet */
    float   low[MIC_NOISE_BLOCKS]; /* quietest frame of each block, dB */
    float   voice;                 /* level of the voice, dB */
    float   held_db;               /* level of the held frame, dB */
    float   gain_db;               /* gain at the end of the last frame */
    uint8_t block;
    uint8_t count;
    uint8_t hold;
} micNoise_t;

/**
 * \brief Whether the noise reduction is in use, as last set (on until
 * then).
 *
 * @return true when in use.
 */
bool mic_noise_on(void);

/**
 * \brief Turn the noise reduction on or off.
 *
 * @param on: true to use it.
 */
void mic_noise_set_on(bool on);

/**
 * \brief Nothing known of the noise or the voice.
 *
 * @param st: state.
 */
void mic_noise_init(micNoise_t *st);

/**
 * \brief A transmission begins: no sound left from the last one. What is
 * known of the noise and the voice is kept.
 *
 * @param st: state.
 */
void mic_noise_begin(micNoise_t *st);

/**
 * \brief One frame in, the frame before it out, in place and at the level
 * it came in.
 *
 * @param st: state.
 * @param pcm: MIC_NOISE_FRAME samples.
 * @param from_db: gain for the first sample, for mic_noise_apply().
 * @param to_db: gain for the last sample.
 * @return true when the frame out is clearly speech: the automatic level
 * may rise on it.
 */
bool mic_noise_process(micNoise_t *st, int16_t *pcm, float *from_db,
                       float *to_db);

/**
 * \brief Turn one frame down, evenly from a gain to another. Nothing
 * changes at 0 dB. Apart from mic_noise_process() so that the automatic
 * level sees the frame before it.
 *
 * @param pcm: MIC_NOISE_FRAME samples.
 * @param from_db: gain for the first sample, 0 or less.
 * @param to_db: gain for the last sample, 0 or less.
 */
void mic_noise_apply(int16_t *pcm, float from_db, float to_db);

#ifdef __cplusplus
}
#endif

#endif /* MIC_NOISE_H */
