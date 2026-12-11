/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Meteomodem M20 radiosonde decoder: Manchester chips at 9600/s, soft
 * decision, checkM10 CRC. Ported from the Sonde M20 overlay of the
 * UV-K1/K5 v3 firmware (uv-k1-k5v3-firmware-custom,
 * App/apps/sondem20/decm20.c, Apache-2.0), itself after the m20mod
 * decoder of radiosonde_auto_rx. Here the samples come at
 * DECM20_SAMPLE_RATE (48 kHz on the C62, 5 samples a chip) instead of the
 * 19.2 kHz of the UV-K5 ADC.
 */

#ifndef DECM20_H
#define DECM20_H

#include <stdbool.h>
#include <stdint.h>
#include "protocols/sonde/sonde_info.h"

#ifdef __cplusplus
extern "C" {
#endif

#define M20_FRAME_LEN 70u
#define M20_BAUD 9600u /**< Manchester chip rate */
#define M20_CHIP_N 64u /**< Rawheader + first soft word */
#define DECM20_SAMPLE_RATE 48000u

typedef struct {
    int32_t meanQ8, ph, integ, h1, pe;
    uint16_t nbit, needBits, guard;
    uint8_t state, inv, sign, half, prev, cpos, nfill;
    int16_t chips[M20_CHIP_N];
    uint8_t frm[M20_FRAME_LEN];
} decm20_t;

/**
 * \brief Clear the decoder.
 */
void decm20_init(decm20_t *d);

/**
 * \brief Search again for a frame, keeping the DC estimate.
 */
void decm20_rearm(decm20_t *d);

/**
 * @return true while a frame is being collected.
 */
bool decm20_busy(const decm20_t *d);

/**
 * \brief Push one sample, a 12-bit level centred anywhere (DC is removed).
 * @return true when a frame is complete: call decm20_parse(), then
 * decm20_rearm().
 */
bool decm20_push(decm20_t *d, uint16_t sample);

/**
 * \brief Check the CRC and fill id, position, altitude, velocity and the
 * raw sensor values.
 * @return false when the CRC fails.
 */
bool decm20_parse(decm20_t *d, sonde_info_t *out);

/**
 * \brief Temperature and humidity from the raw sensor values of a parsed
 * frame (SONDE_HAS_TEMP, rh).
 */
void decm20_sensors(sonde_info_t *in);

#ifdef __cplusplus
}
#endif

#endif /* DECM20_H */
