/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DPMR_H
#define DPMR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DPMR_SYNC_BITS  48
#define DPMR_FRAME_BITS 192
#define DPMR_VOICE_BITS 72

/**
 * Direct-mode header plus one voice codeword.
 * called and own use 24 bits.
 */
typedef struct
{
    uint32_t called;
    uint32_t own;
    uint8_t  voice[9];
}
dpmr_frame_t;

size_t dpmr_sync_dibits(uint8_t *dibits);

int dpmr_frame_encode(const dpmr_frame_t *frame, uint8_t out[24]);
int dpmr_frame_decode(const uint8_t in[24], dpmr_frame_t *frame);

void dpmr_bits_to_dibits(const uint8_t in[24], uint8_t dibits[96]);
void dpmr_dibits_to_bits(const uint8_t dibits[96], uint8_t out[24]);

#ifdef __cplusplus
}
#endif

#endif /* DPMR_H */
