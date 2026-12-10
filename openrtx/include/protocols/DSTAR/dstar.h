/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DSTAR_H
#define DSTAR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1010 dotting, about 53 ms, so the far radio can open. */
#define DSTAR_PRE_BITS 256
#define DSTAR_FS_BITS  15
#define DSTAR_HDR_BITS 660
#define DSTAR_SYNC_BITS (32 + DSTAR_FS_BITS)

/**
 * Radio header. Callsigns are 8 bytes, space padded, not NUL terminated.
 * The suffix is 4 bytes. msg is a 20-character slow-data text, NUL ended.
 */
typedef struct
{
    uint8_t flags[3];
    char    rpt2[8];
    char    rpt1[8];
    char    ur[8];
    char    my[8];
    char    sfx[4];
    char    msg[20];
}
dstar_header_t;

/**
 * \brief Bits the receiver correlates on: 32 bits of 10 then the frame sync.
 *
 * @return number of bits written (DSTAR_SYNC_BITS).
 */
size_t dstar_sync_bits(uint8_t *bits);

/**
 * \brief Encode a radio header to 660 on-air bits (0 or 1).
 *
 * @return 0 on success.
 */
int dstar_header_encode(const dstar_header_t *hdr, uint8_t out[DSTAR_HDR_BITS]);

/**
 * \brief Decode 660 on-air bits.
 *
 * @return 0 when the CRC matches.
 */
int dstar_header_decode(const uint8_t in[DSTAR_HDR_BITS], dstar_header_t *hdr);

/**
 * \brief Pack or unpack the 20-character slow-data text.
 *
 * frames is 10 groups of 3 bytes, the slow-data field of ten voice frames.
 */
/**
 * \brief The header's 41 bytes, CRC included (as repeated in the slow data).
 *
 * @param hdr: the fields.
 * @param raw: flags, RPT2, RPT1, UR, MY, suffix, CRC (low byte first).
 */
void dstar_header_pack(const dstar_header_t *hdr, uint8_t raw[41]);

/**
 * \brief Header fields from its 41 bytes (as repeated in the slow data).
 *
 * @param raw: flags, RPT2, RPT1, UR, MY, suffix, CRC (low byte first).
 * @param hdr: the fields, filled even when the CRC fails.
 * @return 0 when the CRC checks out, -1 otherwise.
 */
int dstar_header_unpack(const uint8_t raw[41], dstar_header_t *hdr);

void dstar_slow_encode(const char msg[20], uint8_t frames[10][3]);
int dstar_slow_decode(const uint8_t frames[10][3], char msg[20]);

#ifdef __cplusplus
}
#endif

#endif /* DSTAR_H */
