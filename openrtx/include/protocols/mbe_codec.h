/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MBE_CODEC_H
#define MBE_CODEC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MBE_DSTAR 0
#define MBE_PLUS  1
#define MBE_PCM   160

/**
 * \brief True when a third-party vocoder was linked in.
 */
bool mbe_available(void);

/**
 * \brief True when that vocoder can encode this mode.
 *
 * The library is not part of this tree. The first call builds the
 * encoder for @p kind. Only one mode is built: the two encoders
 * together do not fit on the radio.
 *
 * @param kind MBE_DSTAR or MBE_PLUS.
 */
bool mbe_can_encode(int kind);

/**
 * \brief Decode one 20 ms voice codeword to 8 kHz PCM.
 *
 * @param kind MBE_DSTAR or MBE_PLUS.
 * @param bits packed MSB first, 72 bits.
 * @return 0 on success.
 */
int mbe_decode(int kind, const uint8_t *bits, int16_t *pcm);

/**
 * \brief Encode 160 PCM samples to a 72-bit codeword.
 *
 * @return 0 on success.
 */
int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits);

/**
 * \brief Decode 49 AMBE+2 parameter bits (YSF DN) to 8 kHz PCM.
 *
 * @param parms 49 bits, MSB first, in the first 7 bytes.
 * @return 0 on success.
 */
int mbe_decode_ambe49(const uint8_t *parms, int16_t *pcm);

/**
 * \brief Encode 160 PCM samples to 49 AMBE+2 parameter bits.
 *
 * @param parms receives 49 bits, MSB first.
 * @return 0 on success.
 */
int mbe_encode_ambe49(const int16_t *pcm, uint8_t *parms);

/**
 * \brief Decode one YSF voice full rate (VW) frame: IMBE 7200x4400.
 *
 * @param air: 144 bits as received (18 bytes, MSB first).
 * @param pcm: 160 output samples.
 * @return 0 on success, -1 when no decoder is built in.
 */
int mbe_decode_imbe_vw(const uint8_t *air, int16_t *pcm);

/**
 * \brief Create the YSF VW (IMBE 7200x4400) encoder, ahead of a transmit.
 *
 * Creating an encoder while transmitting is too slow: call this when
 * the mode is set. Idempotent.
 *
 * @return 0 when the encoder is ready, -1 otherwise.
 */
int mbe_prepare_imbe_vw(void);

/**
 * \brief Encode one YSF voice full rate (VW) frame: IMBE 7200x4400.
 *
 * @param pcm: 160 samples at 8 kHz.
 * @param air: 144 bits to send (18 bytes, MSB first).
 * @return 0 on success, -1 when the encoder is not ready.
 */
int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air);

/**
 * \brief Encode one P25 Phase 1 voice frame: IMBE 7200x4400, with the
 * YSF VW encoder (mbe_prepare_imbe_vw first).
 *
 * @param pcm: 160 samples at 8 kHz.
 * @param bits: 144 bits, one a byte: the eight codewords as sent,
 * before the interleave.
 * @return 0 on success, -1 when the encoder is not ready.
 */
int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits);

#ifdef __cplusplus
}
#endif

#endif /* MBE_CODEC_H */
