/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef NXDN_H
#define NXDN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NXDN_FRAME_BITS 384
#define NXDN_FSW_BITS   20
#define NXDN_VOICE_BITS 288

/* LICH radio channel type. */
#define NXDN_RFCT_RTCH 1

/**
 * One conventional voice frame. payload is 18 bits, MSB first in 3 bytes.
 * voice is 288 bits, MSB first in 36 bytes. The symbol rate is not part
 * of the frame: 2400 sym/s is 6.25 kHz, 4800 sym/s is 12.5 kHz.
 */
typedef struct
{
    uint8_t rfct;
    uint8_t fct;
    uint8_t option;
    uint8_t direction;
    uint8_t ran;
    uint8_t structure;
    uint8_t payload[3];
    uint8_t voice[36];
}
nxdn_frame_t;

/**
 * \brief 10 dibits of the frame sync, for the 4FSK correlator.
 */
size_t nxdn_sync_dibits(uint8_t *dibits);

int nxdn_frame_encode(const nxdn_frame_t *frame, uint8_t out[48]);
int nxdn_frame_decode(const uint8_t in[48], nxdn_frame_t *frame);

/** Expand 384 bits to 192 dibits, MSB pair first. */
void nxdn_bits_to_dibits(const uint8_t in[48], uint8_t dibits[192]);
void nxdn_dibits_to_bits(const uint8_t dibits[192], uint8_t out[48]);

/**
 * Apply the PN95 scrambler to the 182 dibits after the 10-dibit sync.
 * The same call removes it. The sync word itself is left alone.
 */
void nxdn_pn_dibits(uint8_t dibits[192]);

#ifdef __cplusplus
}
#endif

#endif /* NXDN_H */
