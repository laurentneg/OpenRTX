/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef FSK4_H
#define FSK4_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Baseband sample rate of the flat BK4819 path. */
/* Same discriminator rate TETRA already uses on this radio. */
#define FSK4_RATE 48000

/*
 * Dibit 00, 01, 10, 11 maps to +1, +3, -1, -3. That is the NXDN
 * and dPMR air interface.
 */

void fsk4_tx_reset(void);

/**
 * \brief Samples per symbol at FSK4_RATE, or 0 if sym_rate does not divide it.
 */
int fsk4_sps(int sym_rate);

/**
 * \brief Counts for a +1 symbol. +3 is three times this.
 *
 * M17's outer symbol is about 23000 counts at ±2400 Hz, so one hertz
 * is about 9.6 counts on this radio's flat modulator.
 */
void fsk4_set_unit(int counts);

/**
 * \brief Modulate dibits. The symbol centre stays at full level.
 *
 * @return samples written, or 0 if the buffer is too small.
 */

size_t fsk4_mod(const uint8_t *dibits, size_t n, int sym_rate,
                int16_t *out, size_t cap);

/**
 * \brief Demodulate a baseband that starts on a symbol boundary.
 *
 * @return dibits written.
 */
size_t fsk4_demod(const int16_t *in, size_t n, int sym_rate,
                  uint8_t *dibits, size_t cap);

/**
 * \brief Find a dibit sync word.
 *
 * Either polarity is accepted. fsk4_sync_inverted() says which one
 * the last successful call used.
 *
 * @return sample index of the first sync symbol, or -1.
 */
int fsk4_sync(const int16_t *in, size_t n, int sym_rate,
              const uint8_t *sync, size_t ns);

/**
 * \brief Non-zero when the last fsk4_sync() match was inverted.
 *
 * An inverted dibit is the air dibit with bit 0x2 flipped.
 */
int fsk4_sync_inverted(void);

#ifdef __cplusplus
}
#endif

#endif /* FSK4_H */
