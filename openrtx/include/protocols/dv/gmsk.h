/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef GMSK_H
#define GMSK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Same discriminator rate TETRA already uses on this radio. */
#define GMSK_RATE 48000
#define GMSK_BPS  4800

/**
 * \brief Samples produced for nbits, including the gaussian tail.
 */
size_t gmsk_samples(size_t nbits);

/**
 * \brief Sample index of a bit center, relative to the start of gmsk_mod().
 */
size_t gmsk_bit_center(size_t bit_index);

/**
 * \brief Gaussian-filtered NRZ at 4800 bit/s. A 1 raises the frequency.
 *
 * The result includes the filter tail and starts from silence. The
 * sync correlator uses this. A transmission uses gmsk_tx() so the
 * tail of one frame is the start of the next.
 *
 * @return samples written, or 0 if the buffer is too small.
 */
size_t gmsk_mod(const uint8_t *bits, size_t nbits,
                int16_t *out, size_t cap);

/**
 * \brief Forget the samples still inside the transmit filter.
 */
void gmsk_tx_reset(void);

/**
 * \brief Continue a transmission. Writes nbits * (GMSK_RATE / GMSK_BPS)
 * samples and keeps the filter state for the next call.
 *
 * @return samples written, or 0 if the buffer is too small.
 */
size_t gmsk_tx(const uint8_t *bits, size_t nbits,
               int16_t *out, size_t cap);

/**
 * \brief Slice a buffer that is the start of a gmsk_mod() waveform.
 *
 * @return bits written.
 */
size_t gmsk_demod(const int16_t *in, size_t nsamp,
                  uint8_t *bits, size_t nbits);

/**
 * \brief Find a sync bit pattern in a discriminator buffer.
 *
 * The index is the start of the first sync bit, the same origin
 * gmsk_demod() uses. A match of either polarity is accepted.
 *
 * @return sample index, or -1.
 */
int gmsk_sync(const int16_t *in, size_t nsamp,
              const uint8_t *bits, size_t nbits);

/**
 * \brief Non-zero when the last gmsk_sync() match was inverted.
 */
int gmsk_sync_inverted(void);

#ifdef __cplusplus
}
#endif

#endif /* GMSK_H */
