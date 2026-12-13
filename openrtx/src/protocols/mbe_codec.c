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

int mbe_decode_ambe49(const uint8_t *parms, int16_t *pcm)
{
    (void) parms;
    (void) pcm;
    return -1;
}

int mbe_encode_ambe49(const int16_t *pcm, uint8_t *parms)
{
    (void) pcm;
    (void) parms;
    return -1;
}

int mbe_decode_imbe_vw(const uint8_t *air, int16_t *pcm)
{
    (void) air;
    (void) pcm;
    return -1;
}

int mbe_prepare_imbe_vw(void)
{
    return -1;
}

int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air)
{
    (void) pcm;
    (void) air;
    return -1;
}

int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits)
{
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
static MBE_STORE mbe_parms tx_cur, tx_prev, tx_enh;
static int parms_ready;
static int tx_ready;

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

/*
 * AMBE+2 on-air dibit i: the high bit lands in fr[w][x] and the low
 * bit in fr[y][z]. NXDN, dPMR and YSF V/D-1 share this map.
 */
static const int plus_w[36] = {
    0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1,
    0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 2,
    0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2
};
static const int plus_x[36] = {
    23, 10, 22, 9, 21, 8, 20, 7, 19, 6, 18, 5,
    17, 4, 16, 3, 15, 2, 14, 1, 13, 0, 12, 10,
    11, 9, 10, 8, 9, 7, 8, 6, 7, 5, 6, 4
};
static const int plus_y[36] = {
    0, 2, 0, 2, 0, 2, 0, 2, 0, 3, 0, 3,
    1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3,
    1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3
};
static const int plus_z[36] = {
    5, 3, 4, 2, 3, 1, 2, 0, 1, 13, 0, 12,
    22, 11, 21, 10, 20, 9, 19, 8, 18, 7, 17, 6,
    16, 5, 15, 4, 14, 3, 13, 2, 12, 1, 11, 0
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
            fr[row][col] = bit_get(bits, i) ? 1 : 0;
        }
    }
    if (kind != MBE_DSTAR) {
        for (i = 0; i < 36; i++) {
            fr[plus_w[i]][plus_x[i]] = bit_get(bits, 2 * i) ? 1 : 0;
            fr[plus_y[i]][plus_z[i]] =
                bit_get(bits, 2 * i + 1) ? 1 : 0;
        }
    }
}

/*
 * Receive level. The vocoder's own short conversion clipped loud
 * speech before anything here could lower it; only whispers came
 * through clean. A fixed float factor was no better: the float scale
 * differs between vocoder versions and the voice became inaudible.
 *
 * So the level is set from the signal itself, whatever its scale:
 * the peak of each 20 ms frame, held and decaying slowly (about 3 s
 * to halve), is brought to MBE_RX_TARGET. A loud frame raises the
 * hold before it is scaled, so it is never clipped. Pauses do not
 * lower the hold quickly, so noise is not pumped up between words.
 */
#define MBE_RX_TARGET 10000.0f /* peak of speech, about -10 dBFS */
#define MBE_RX_KNEE   14000.0f /* safety: linear below, compressed above */
#define MBE_RX_CEIL   30000.0f /* never reached: no hard clip */
#define MBE_RX_DECAY  0.985f   /* hold decay per 20 ms frame: 1 s to halve */
#define MBE_RX_ATTACK 2.0f     /* hold rise per frame, at most */
#define MBE_RX_FLOOR  16.0f    /* hold never below the call's peak / 16 */

static float rx_hold;
static float rx_long;

static void pcm_from_float(const float *in, int16_t *pcm)
{
    const float room = MBE_RX_CEIL - MBE_RX_KNEE;
    float peak = 0.0f;
    float gain;
    unsigned i;

    for (i = 0; i < MBE_PCM; i++) {
        float a = (in[i] < 0.0f) ? -in[i] : in[i];

        if (a > peak && a < 1.0e30f)
            peak = a;
    }
    /*
     * A frame with bit errors can come out far louder than speech.
     * Taken whole, it held the gain down for many seconds and the
     * voice seemed to drop out. The hold rises by MBE_RX_ATTACK at
     * most per frame; the limiter below takes the rest of the spike.
     */
    rx_hold *= MBE_RX_DECAY;
    if (peak > rx_hold) {
        if (rx_hold > 1.0e-6f && peak > rx_hold * MBE_RX_ATTACK)
            rx_hold *= MBE_RX_ATTACK;
        else
            rx_hold = peak;
    }
    /*
     * In pauses the hold keeps falling. Without a floor the gain grew
     * until vocoder noise was as loud as speech.
     */
    rx_long *= 0.999f;
    if (rx_hold > rx_long)
        rx_long = rx_hold;
    if (rx_hold < rx_long / MBE_RX_FLOOR)
        rx_hold = rx_long / MBE_RX_FLOOR;
    gain = (rx_hold > 0.0f) ? MBE_RX_TARGET / rx_hold : 0.0f;

    for (i = 0; i < MBE_PCM; i++) {
        float x = in[i] * gain;
        float a = (x < 0.0f) ? -x : x;

        if (!(a <= MBE_RX_CEIL))
            a = MBE_RX_CEIL;
        if (a > MBE_RX_KNEE) {
            float over = a - MBE_RX_KNEE;

            a = MBE_RX_KNEE + over / (1.0f + over / room);
        }
        pcm[i] = (int16_t) ((x < 0.0f) ? -a : a);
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
    mbe_encoder_options opts;
    static int dstar_failed;
    mbe_encoder **slot;

    slot = (kind == MBE_DSTAR) ? &dstar : &plus;
    if (*slot != NULL || (kind == MBE_DSTAR && dstar_failed))
        return *slot;

    mbe_encoderDefaultOptions(&opts);
    opts.tone_detect = 0;
    *slot = mbe_encoderCreate((kind == MBE_DSTAR)
                              ? MBE_RATE_AMBE3600x2400
                              : MBE_RATE_AMBE3600x2450,
                              &opts);
    /*
     * D-STAR: never retry, a create while transmitting is what hung
     * the radio. AMBE+2 (NXDN, C4FM) is unchanged.
     */
    if (*slot == NULL && kind == MBE_DSTAR)
        dstar_failed = 1;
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
    float out[MBE_PCM];
    int err = 0;
    int err2 = 0;
    char text[64];

    if (bits == NULL || pcm == NULL)
        return -1;
    parms_init();
    bits_to_fr(kind, bits, fr);
    memset(text, 0, sizeof(text));
    if (kind == MBE_DSTAR) {
        mbe_processAmbe3600x2400Framef(out, &err, &err2, text, fr, data,
                                      &cur_p, &prev_p, &enh_p, 3);
    } else {
        mbe_processAmbe3600x2450Framef(out, &err, &err2, text, fr, data,
                                      &cur_p, &prev_p, &enh_p, 3);
    }
    pcm_from_float(out, pcm);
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

static void pack49(const char d[49], uint8_t *parms)
{
    unsigned i;

    memset(parms, 0, 7);
    for (i = 0; i < 49; i++) {
        if (d[i] & 1)
            parms[i >> 3] = (uint8_t) (parms[i >> 3] |
                (uint8_t) (0x80u >> (i & 7)));
    }
}

int mbe_decode_ambe49(const uint8_t *parms, int16_t *pcm)
{
    char d[49];
    float out[MBE_PCM];
    int err = 0;
    int err2 = 0;
    char text[64];
    unsigned i;

    if (parms == NULL || pcm == NULL)
        return -1;
    parms_init();
    for (i = 0; i < 49; i++)
        d[i] = bit_get(parms, i) ? 1 : 0;
    memset(text, 0, sizeof(text));
    mbe_processAmbe2450Dataf(out, &err, &err2, text, d,
                             &cur_p, &prev_p, &enh_p, 3);
    pcm_from_float(out, pcm);
    return 0;
}

/*
 * YSF VW: the 144 air bits go to the IMBE frame through the YSF VW
 * interleave (mbevocoder's layout); mbelib then does the FEC, the
 * de-whitening and the synthesis. Same parameter state as AMBE: one
 * mode runs at a time.
 */
int mbe_decode_imbe_vw(const uint8_t *air, int16_t *pcm)
{
    char bits[144];
    char fr[8][23];
    char d[88];
    float out[MBE_PCM];
    int err = 0;
    int err2 = 0;
    char text[64];
    unsigned i;

    if (air == NULL || pcm == NULL)
        return -1;
    parms_init();
    for (i = 0; i < 144; i++)
        bits[i] = bit_get(air, i) ? 1 : 0;
    if (mbe_imbeFrameFromBits(MBE_LAYOUT_YSF_VW, bits, fr) != 0)
        return -1;
    memset(text, 0, sizeof(text));
    mbe_processImbe7200x4400Framef(out, &err, &err2, text, fr, d,
                                  &cur_p, &prev_p, &enh_p, 3);
    pcm_from_float(out, pcm);
    return 0;
}

/* YSF VW transmit: created when the mode is set, never at PTT. */
static mbe_encoder *imbe_vw;

int mbe_prepare_imbe_vw(void)
{
    mbe_encoder_options opts;

    if (imbe_vw != NULL)
        return 0;
    mbe_encoderDefaultOptions(&opts);
    opts.tone_detect = 0;
    imbe_vw = mbe_encoderCreate(MBE_RATE_IMBE7200x4400, &opts);
    return (imbe_vw != NULL) ? 0 : -1;
}

int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air)
{
    char raw[144];
    unsigned i;

    if (imbe_vw == NULL || pcm == NULL || air == NULL)
        return -1;
    if (mbe_encoderEncode(imbe_vw, pcm, MBE_LAYOUT_YSF_VW, raw) != 0)
        return -1;
    memset(air, 0, 18);
    for (i = 0; i < 144; i++) {
        if (raw[i])
            air[i >> 3] = (uint8_t) (air[i >> 3] | (0x80u >> (i & 7)));
    }
    return 0;
}

/*
 * P25 Phase 1 voice: the same IMBE encoder as YSF VW (one mode runs at
 * a time), its eight codewords as sent (23, 23, 23, 23, 15, 15, 15, 7
 * bits, each from its highest bit), one bit a byte; P25Tx interleaves
 * them. dmrSpeech_imbe reads them back the same way.
 */
int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits)
{
    static const uint8_t len[8] = { 23, 23, 23, 23, 15, 15, 15, 7 };
    char fr[8][23];
    unsigned i, j, k = 0;

    if (imbe_vw == NULL || pcm == NULL || bits == NULL)
        return -1;
    if (mbe_encoderEncodeImbeFrame(imbe_vw, pcm, fr) != 0)
        return -1;
    for (i = 0; i < 8; i++) {
        for (j = 0; j < len[i]; j++)
            bits[k++] = (uint8_t) (fr[i][len[i] - 1 - j] & 1);
    }
    return 0;
}

int mbe_encode_ambe49(const int16_t *pcm, uint8_t *parms)
{
    uint8_t air[9];
    char fr[4][24];
    char data[49];
    int16_t dump[MBE_PCM];
    int err = 0;
    int err2 = 0;
    char text[64];

    if (pcm == NULL || parms == NULL)
        return -1;
    if (mbe_encode(MBE_PLUS, pcm, air) != 0)
        return -1;
    if (!tx_ready) {
        mbe_initMbeParms(&tx_cur, &tx_prev, &tx_enh);
        tx_ready = 1;
    }
    bits_to_fr(MBE_PLUS, air, fr);
    /*
     * Only the 49 parameter bits are needed: FEC and descrambling,
     * without the speech synthesis. The full decode doubled the cost
     * of a DN block and the encoder fell behind (DN audio cut on the
     * FT5D while V/D1 was clean).
     */
    (void) dump;
    (void) err2;
    (void) text;
    err = mbe_eccAmbe3600x2450C0(fr);
    mbe_demodulateAmbe3600x2450Data(fr);
    err += mbe_eccAmbe3600x2450Data(fr, data);
    (void) err;
    pack49(data, parms);
    return 0;
}

#endif
