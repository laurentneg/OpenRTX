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
 * voice is 288 bits, MSB first in 36 bytes. OpenRTX sends this frame
 * at 2400 sym/s, the 6.25 kHz channel.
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

/**
 * \brief Direct-mode announcement: VCALL, or TX_REL when release is set.
 *
 * Both FACCH1 halves carry the same 80-bit message. The SACCH is idle.
 * @return 0 on success.
 */
int nxdn_header_encode(uint8_t ran, uint16_t src, uint16_t dst,
                       int release, uint8_t out[48]);

/**
 * Layer 3 message (80 bits) of a frame whose payload is FACCH1 (header,
 * TX_REL, or a stolen voice half): the first half with a good CRC-12.
 *
 * @param in: frame bits, after the PN descrambler.
 * @param l3: receives the 10 bytes of the message.
 * @return 0 when a FACCH1 half decoded, -1 otherwise.
 */
int nxdn_facch1_decode(const uint8_t in[48], uint8_t l3[10]);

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
