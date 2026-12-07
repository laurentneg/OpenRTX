/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/DPMR/dpmr.h"
#include <string.h>

/*
 * 48-bit direct-mode sync used as FS2 by the common implementations of
 * ETSI TS 102 658, then a header (type, called id, own id, CRC) and one
 * 72-bit voice codeword. Symbol rate is 2400, the 6.25 kHz channel.
 *
 * The UV-32DM firmware has no dPMR modem, so this layer stays on that
 * ETSI layout. Called and own IDs are the 24-bit fields of the header.
 */
static const uint8_t sync_bytes[6] = {
    0x57, 0xff, 0x5f, 0x75, 0xd5, 0xdd
};

static int bit_get(const uint8_t *p, unsigned i)
{
    return (p[i >> 3] & (uint8_t) (0x80u >> (i & 7))) != 0;
}

static void bit_set(uint8_t *p, unsigned i, int b)
{
    uint8_t mask = (uint8_t) (0x80u >> (i & 7));

    if (b)
        p[i >> 3] = (uint8_t) (p[i >> 3] | mask);
    else
        p[i >> 3] = (uint8_t) (p[i >> 3] & (uint8_t) ~mask);
}

static uint16_t crc16(const uint8_t *data, unsigned n)
{
    uint16_t crc = 0xffff;
    unsigned i;

    for (i = 0; i < n; i++) {
        int b;

        crc ^= (uint16_t) data[i] << 8;
        for (b = 0; b < 8; b++) {
            if (crc & 0x8000)
                crc = (uint16_t) ((crc << 1) ^ 0x1021);
            else
                crc = (uint16_t) (crc << 1);
        }
    }
    return crc;
}

size_t dpmr_sync_dibits(uint8_t *dibits)
{
    unsigned i;

    for (i = 0; i < 24; i++) {
        int b0 = bit_get(sync_bytes, 2 * i);
        int b1 = bit_get(sync_bytes, 2 * i + 1);

        dibits[i] = (uint8_t) ((b0 << 1) | b1);
    }
    return 24;
}

int dpmr_frame_encode(const dpmr_frame_t *frame, uint8_t out[24])
{
    uint8_t body[9];
    uint16_t crc;
    unsigned i;

    if (frame == NULL || out == NULL)
        return -1;

    memset(out, 0, 24);
    for (i = 0; i < DPMR_SYNC_BITS; i++)
        bit_set(out, i, bit_get(sync_bytes, i));

    body[0] = 0x01;
    body[1] = (uint8_t) ((frame->called >> 16) & 0xff);
    body[2] = (uint8_t) ((frame->called >> 8) & 0xff);
    body[3] = (uint8_t) (frame->called & 0xff);
    body[4] = (uint8_t) ((frame->own >> 16) & 0xff);
    body[5] = (uint8_t) ((frame->own >> 8) & 0xff);
    body[6] = (uint8_t) (frame->own & 0xff);
    crc = crc16(body, 7);
    body[7] = (uint8_t) (crc >> 8);
    body[8] = (uint8_t) crc;

    for (i = 0; i < 72; i++)
        bit_set(out, DPMR_SYNC_BITS + i, bit_get(body, i));
    for (i = 0; i < DPMR_VOICE_BITS; i++)
        bit_set(out, DPMR_SYNC_BITS + 72 + i, bit_get(frame->voice, i));
    return 0;
}

int dpmr_frame_decode(const uint8_t in[24], dpmr_frame_t *frame)
{
    uint8_t body[9];
    uint16_t got;
    uint16_t expect;
    unsigned i;

    if (in == NULL || frame == NULL)
        return -1;

    for (i = 0; i < DPMR_SYNC_BITS; i++) {
        if (bit_get(in, i) != bit_get(sync_bytes, i))
            return -1;
    }
    memset(body, 0, sizeof(body));
    for (i = 0; i < 72; i++)
        bit_set(body, i, bit_get(in, DPMR_SYNC_BITS + i));

    got = (uint16_t) ((body[7] << 8) | body[8]);
    expect = crc16(body, 7);
    if (got != expect || body[0] != 0x01)
        return -1;

    memset(frame, 0, sizeof(*frame));
    frame->called = ((uint32_t) body[1] << 16) |
                    ((uint32_t) body[2] << 8) | body[3];
    frame->own = ((uint32_t) body[4] << 16) |
                 ((uint32_t) body[5] << 8) | body[6];
    for (i = 0; i < DPMR_VOICE_BITS; i++)
        bit_set(frame->voice, i, bit_get(in, DPMR_SYNC_BITS + 72 + i));
    return 0;
}

void dpmr_bits_to_dibits(const uint8_t in[24], uint8_t dibits[96])
{
    unsigned i;

    for (i = 0; i < 96; i++) {
        int b0 = bit_get(in, 2 * i);
        int b1 = bit_get(in, 2 * i + 1);

        dibits[i] = (uint8_t) ((b0 << 1) | b1);
    }
}

void dpmr_dibits_to_bits(const uint8_t dibits[96], uint8_t out[24])
{
    unsigned i;

    memset(out, 0, 24);
    for (i = 0; i < 96; i++) {
        bit_set(out, 2 * i, (dibits[i] >> 1) & 1);
        bit_set(out, 2 * i + 1, dibits[i] & 1);
    }
}
