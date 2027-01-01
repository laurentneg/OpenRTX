/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CSK6_CODEC_H
#define CSK6_CODEC_H

#include <interfaces/audio.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * C62 audio through the CSK6 codec and DSP: one 48 kHz stereo stream each way,
 * microphone/speaker on the left and the BK4819 on the right. The device
 * configuration is a bool, true for capture.
 */
extern const struct audioDriver csk6_codec_audio_driver;

/**
 * Configure the codec and start the DSP audio worker.
 * @return zero on success, a negative error code on failure.
 */
int csk6codec_init(void);

/** Cancel streams, join the worker and release DSP audio resources. */
void csk6codec_terminate(void);

/**
 * Enable or disable DSP audio for a board-selected route.
 * The caller handles GPIOs and radio AF muxing and ensures route compatibility.
 *
 * @param source: audio source.
 * @param sink: audio destination.
 * @param enabled: true to enable, false to disable and cancel its stream.
 */
void csk6codec_setRoute(enum AudioSource source, enum AudioSink sink,
                        bool enabled);

/**
 * When the transmit stream (MCU to the BK4819) last handed a half to the
 * DSP: the samples of the stream up to then, from its start, and the time.
 * A sample reaches the air a fixed delay after it is handed over.
 *
 * @param samples: samples of the stream handed over, at its own rate.
 * @param us: k_uptime time of the hand-over, microseconds.
 * @return false before the first half of the stream.
 */
bool csk6codec_rtxClock(uint32_t *samples, int64_t *us);

#ifdef __cplusplus
}
#endif

#endif /* CSK6_CODEC_H */
