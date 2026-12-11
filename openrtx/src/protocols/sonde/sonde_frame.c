/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/sonde/sonde_frame.h"
#include <string.h>

static void put_le32(uint8_t *p, int32_t v)
{
    uint32_t u = (uint32_t)v;

    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    p[2] = (uint8_t)(u >> 16);
    p[3] = (uint8_t)(u >> 24);
}

void sonde_frame_build(const sonde_info_t *in, uint8_t *out)
{
    uint8_t x = 0;

    out[0] = 0xAA;
    out[1] = 0x55;
    out[2] = 0x08;
    /* The 24 bytes the UV-K5 copies from its sonde_info_t. */
    memcpy(out + 3, in->id, sizeof(in->id));
    put_le32(out + 15, in->latS);
    put_le32(out + 19, in->lonS);
    put_le32(out + 23, in->alt_m);
    out[27] = SONDE_FRAME_SRC;
    for (unsigned i = 2; i < 28; i++)
        x ^= out[i];
    out[28] = x;
}
