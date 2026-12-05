/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/mbe_codec.h"
#include <string.h>

#if !defined(CONFIG_MBE)

bool mbe_available(void)
{
    return false;
}

bool mbe_can_encode(int kind)
{
    (void) kind;
    return false;
}

int mbe_decode(int kind, const uint8_t *bits, int16_t *pcm)
{
    (void) kind;
    (void) bits;
    (void) pcm;
    return -1;
}

int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits)
{
    (void) kind;
    (void) pcm;
    (void) bits;
    return -1;
}

#else

#include <mbelib/mbelib.h>
#include <mbevocoder/mbevocoder.h>

#if defined(PLATFORM_C62)
#define MBE_STORE __attribute__((section(".psram_section.mbe")))
#else
#define MBE_STORE
#endif

static MBE_STORE mbe_parms cur_p, prev_p, enh_p;
static int parms_ready;

/* D-STAR on-air bit i lands in ambe_fr[w][x]. */
static const int dstar_w[72] = {
    0, 0, 3, 2, 1, 1, 0, 0, 1, 1, 0, 0,
    3, 2, 1, 1, 3, 2, 1, 1, 0, 0, 3, 2,
    0, 0, 3, 2, 1, 1, 0, 0, 1, 1, 0, 0,
    3, 2, 1, 1, 3, 2, 1, 1, 0, 0, 3, 2,
    0, 0, 3, 2, 1, 1, 0, 0, 1, 1, 0, 0,
    3, 2, 1, 1, 3, 3, 2, 1, 0, 0, 3, 3
};
static const int dstar_x[72] = {
    10, 22, 11, 9, 10, 22, 11, 23, 8, 20, 9, 21,
    10, 8, 9, 21, 8, 6, 7, 19, 8, 20, 9, 7,
    6, 18, 7, 5, 6, 18, 7, 19, 4, 16, 5, 17,
    6, 4, 5, 17, 4, 2, 3, 15, 4, 16, 5, 3,
    2, 14, 3, 1, 2, 14, 3, 15, 0, 12, 1, 13,
    2, 0, 1, 13, 0, 12, 10, 11, 0, 12, 1, 13
};

static int bit_get(const uint8_t *p, unsigned i)
{
    return (p[i >> 3] & (uint8_t) (0x80u >> (i & 7))) != 0;
}

static void bits_to_fr(int kind, const uint8_t *bits, char fr[4][24])
{
    unsigned i;

    memset(fr, 0, 4 * 24);
    for (i = 0; i < 72; i++) {
        int row;
        int col;

        if (kind == MBE_DSTAR) {
            row = dstar_w[i];
            col = dstar_x[i];
        } else {
            row = (int) (i / 24);
            col = (int) (i % 24);
        }
        fr[row][col] = bit_get(bits, i) ? 1 : 0;
    }
}

static void parms_init(void)
{
    if (parms_ready)
        return;
    mbe_initMbeParms(&cur_p, &prev_p, &enh_p);
    parms_ready = 1;
}

bool mbe_available(void)
{
    return true;
}

static mbe_encoder *encoder_for(int kind)
{
    static mbe_encoder *dstar;
    static mbe_encoder *plus;
    mbe_encoder **slot;
    mbe_encoder_options opts;

    slot = (kind == MBE_DSTAR) ? &dstar : &plus;
    if (*slot != NULL)
        return *slot;

    mbe_encoderDefaultOptions(&opts);
    opts.tone_detect = 0;
    *slot = mbe_encoderCreate((kind == MBE_DSTAR)
                              ? MBE_RATE_AMBE3600x2400
                              : MBE_RATE_AMBE3600x2450,
                              &opts);
    return *slot;
}

bool mbe_can_encode(int kind)
{
    return encoder_for(kind) != NULL;
}

int mbe_decode(int kind, const uint8_t *bits, int16_t *pcm)
{
    char fr[4][24];
    char data[49];
    int err = 0;
    int err2 = 0;
    char text[64];

    if (bits == NULL || pcm == NULL)
        return -1;
    parms_init();
    bits_to_fr(kind, bits, fr);
    memset(text, 0, sizeof(text));
    if (kind == MBE_DSTAR) {
        mbe_processAmbe3600x2400Frame(pcm, &err, &err2, text, fr, data,
                                     &cur_p, &prev_p, &enh_p, 3);
    } else {
        mbe_processAmbe3600x2450Frame(pcm, &err, &err2, text, fr, data,
                                     &cur_p, &prev_p, &enh_p, 3);
    }
    return 0;
}

int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits)
{
    mbe_encoder *enc;
    mbe_layout layout;
    char raw[72];
    unsigned i;

    enc = encoder_for(kind);
    if (enc == NULL || pcm == NULL || bits == NULL)
        return -1;

    layout = (kind == MBE_DSTAR) ? MBE_LAYOUT_DSTAR : MBE_LAYOUT_DMR;
    if (mbe_encoderEncode(enc, pcm, layout, raw) != 0)
        return -1;

    memset(bits, 0, 9);
    for (i = 0; i < 72; i++) {
        if (raw[i])
            bits[i >> 3] = (uint8_t) (bits[i >> 3] |
                (uint8_t) (0x80u >> (i & 7)));
    }
    return 0;
}

#endif
