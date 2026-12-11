/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Johan Denoyer (F4WAT)
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Ported from App/apps/kisstnc/kisstnc_app.c of the UV-K1/K5 v3 custom
 * firmware (Apache-2.0): the demodulator of the APRS RX app by Armel
 * F4HWN, the HDLC and duplicate check of the KISS TNC app by Johan
 * Denoyer F4WAT, constants unchanged. Only the modulator is new: the
 * K5 switched the BK4829 tone generator at each bit, here the tones are
 * written as samples.
 */

#include "protocols/aprs/afsk1200.h"
#include <string.h>

/* ---- demodulator (APRS RX, aprsrx/test/model_rx.py class Demod) ---- */
#define BP_B0 5356
#define BP_A1 (-10714)
#define BP_A2 5673
#define AGC_ATT 5
#define AGC_DEC 10
#define PK_MIN 16
#define PLL_STEP 8192
#define PLL_CTR 36864
#define PLL_SHIFT 2
#define PRE_BITS 24u
#define FCS_GOOD 0xF0B8u
#define DUP_MS 1000u

/* 127 cos(2 pi f n / 9600): one period of 1200 Hz, one of 2200 Hz. */
static const int8_t cos1200[8] = { 127, 90, 0, -90, -127, -90, 0, 90 };
static const int8_t cos2200[48] = {
    127,  17,   -123, -49,  110,  77,   -90, -101, 64,   117,  -33,  -126,
    0,    126,  33,   -117, -63,  101,  90,  -77,  -110, 49,   123,  -17,
    -127, -17,  123,  49,   -110, -77,  90,  101,  -64,  -117, 33,   126,
    0,    -126, -33,  117,  63,   -101, -90, 77,   110,  -49,  -123, 17,
};

uint16_t ax25_fcs(const uint8_t *f, uint16_t n)
{
    uint16_t c = 0xFFFFu;

    for (uint16_t i = 0; i < n; i++) {
        c ^= f[i];
        for (uint8_t b = 0; b < 8u; b++)
            c = (c & 1u) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

static uint16_t crc_byte(uint16_t c, uint8_t v)
{
    c ^= v;
    for (uint8_t i = 0; i < 8u; i++)
        c = (c & 1u) ? (uint16_t)((c >> 1) ^ 0x8408u) : (uint16_t)(c >> 1);
    return c;
}

void afsk_demod_init(afsk_demod_t *d, afsk_frame_cb cb, void *ctx)
{
    memset(d, 0, sizeof(*d));
    d->dc = 2048 << 4;
    d->pm = 64;
    d->ps = 64;
    d->sl[0].wa = 2;
    d->sl[0].wb = 3;
    d->sl[1].wa = 1;
    d->sl[1].wb = 1;
    d->sl[2].wa = 3;
    d->sl[2].wb = 2;
    d->cb = cb;
    d->ctx = ctx;
}

static bool call_char(uint8_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ';
}

/* A good frame from a slicer, given unless another slicer just gave it.
 * The FCS is checked, then stripped. */
static void accept(afsk_demod_t *d, const afsk_slicer_t *m)
{
    uint16_t n = m->n;
    uint32_t t = d->now_ms;

    if (!(n == d->dup_len && m->buf[n - 1] == d->dup_f1
          && m->buf[n - 2] == d->dup_f0 && t - d->dup_ms < DUP_MS)) {
        if (d->cb != NULL)
            d->cb(m->buf, (uint16_t)(n - 2u), d->ctx);
        d->dup_len = n;
        d->dup_f0 = m->buf[n - 2];
        d->dup_f1 = m->buf[n - 1];
    }
    d->dup_ms = t;
}

/* HDLC: one bit after NRZI. A TNC passes every AX.25 frame with a good
 * FCS whose address field ends (no APRS-only UI check). */
static void hdlc_bit(afsk_demod_t *d, afsk_slicer_t *m, uint8_t b)
{
    if (m->bits < 255u)
        m->bits++;
    m->sr = (uint8_t)((m->sr >> 1) | (b << 7));
    if (m->sr == 0x7Eu) {
        bool ok = m->inframe && m->n >= AX25_FRAME_MIN && m->crc == FCS_GOOD;

        if (ok) {
            uint16_t e = 13;

            while (!(m->buf[e] & 1u) && e + 7u < m->n - 2u)
                e += 7;
            ok = (m->buf[e] & 1u) && e + 1u < m->n - 2u;
        }
        m->pre = m->bits == 8u;
        m->bits = 0;
        if (ok)
            accept(d, m);
        m->inframe = 1;
        m->hdr = 1;
        m->n = 0;
        m->crc = 0xFFFFu;
        m->ones = m->byte = m->nb = 0;
        return;
    }
    if (b) {
        if (++m->ones > 6u) {
            m->ones = 7;
            m->inframe = 0;
            return;
        }
    } else {
        if (m->ones == 5u) {
            m->ones = 0;
            return;
        }
        m->ones = 0;
    }
    if (!m->inframe)
        return;
    m->byte |= (uint8_t)(b << m->nb);
    if (++m->nb == 8u) {
        if (m->n < AX25_FRAME_MAX) {
            m->crc = crc_byte(m->crc, m->byte);
            if (m->n < 6u
                && ((m->byte & 1u) || !call_char((uint8_t)(m->byte >> 1))))
                m->hdr = 0;
            m->buf[m->n++] = m->byte;
        } else {
            m->inframe = 0;
        }
        m->byte = m->nb = 0;
    }
}

static bool slicer_busy(const afsk_slicer_t *m)
{
    return (m->pre && m->bits < PRE_BITS) || (m->inframe && m->n && m->hdr);
}

bool afsk_demod_busy(const afsk_demod_t *d)
{
    for (unsigned k = 0; k < AFSK_SLICERS; k++)
        if (slicer_busy(&d->sl[k]))
            return true;
    return false;
}

static int32_t mag(int32_t i, int32_t q)
{
    if (i < 0)
        i = -i;
    if (q < 0)
        q = -q;
    if (i < q) {
        int32_t t = i;
        i = q;
        q = t;
    }
    return i + (q >> 2) + (q >> 3);
}

static int32_t tone(int32_t i, int32_t q, int32_t *pk)
{
    int32_t mt = mag(i, q), p = *pk;

    p += mt > p ? (mt - p) >> AGC_ATT : -(p >> AGC_DEC);
    if (p < PK_MIN)
        p = PK_MIN;
    *pk = p;
    return mt;
}

static void slice(afsk_demod_t *d, afsk_slicer_t *m, int32_t a, int32_t b)
{
    int32_t v = a * m->wa - b * m->wb;

    m->phase += PLL_STEP;
    if ((v > 0) != (m->dprev > 0))
        m->phase += (PLL_CTR - m->phase) >> PLL_SHIFT;
    m->dprev = v;
    if (m->phase >= 65536) {
        uint8_t lv = v > 0;

        m->phase -= 65536;
        hdlc_bit(d, m, lv == m->last);
        m->last = lv;
    }
}

void afsk_demod_push(afsk_demod_t *m, int32_t adc, uint32_t now_ms)
{
    int32_t x, y, p, mm, ms, a, b;
    int16_t *o;
    uint32_t k;

    m->now_ms = now_ms;
    m->dc += ((adc << 4) - m->dc) >> 6;
    x = adc - (m->dc >> 4);
    y = (BP_B0 * (x - m->x2) - BP_A1 * m->y1 - BP_A2 * m->y2) >> 14;
    m->x2 = m->x1;
    m->x1 = x;
    m->y2 = m->y1;
    m->y1 = y;
    o = m->ring[m->r];
    k = m->ks + 12u;
    if (k >= 48u)
        k -= 48u;
    p = (y * cos1200[m->r]) >> 8;
    m->im += p - o[0];
    o[0] = (int16_t)p;
    p = (y * cos1200[(m->r + 6u) & 7u]) >> 8;
    m->qm += p - o[1];
    o[1] = (int16_t)p;
    p = (y * cos2200[m->ks]) >> 8;
    m->is += p - o[2];
    o[2] = (int16_t)p;
    p = (y * cos2200[k]) >> 8;
    m->qs += p - o[3];
    o[3] = (int16_t)p;
    m->r = (m->r + 1u) & 7u;
    if (++m->ks >= 48u)
        m->ks = 0;
    mm = tone(m->im, m->qm, &m->pm);
    ms = tone(m->is, m->qs, &m->ps);
    a = mm * m->ps;
    b = ms * m->pm;
    for (unsigned s = 0; s < AFSK_SLICERS; s++)
        slice(m, &m->sl[s], a, b);
}

/* ---- modulator: NRZI, a 0 changes the tone, 40 samples a bit ---- */
#define SPB (AFSK_TX_RATE / 1200u)
#define INC_MARK 107374182u  /* 2^32 x 1200 / 48000 */
#define INC_SPACE 196852669u /* 2^32 x 2200 / 48000 */

static const int16_t sine[256] = {
    0,      804,    1608,   2410,   3212,   4011,   4808,   5602,   6393,
    7179,   7962,   8739,   9512,   10278,  11039,  11793,  12539,  13279,
    14010,  14732,  15446,  16151,  16846,  17530,  18204,  18868,  19519,
    20159,  20787,  21403,  22005,  22594,  23170,  23731,  24279,  24811,
    25329,  25832,  26319,  26790,  27245,  27683,  28105,  28510,  28898,
    29268,  29621,  29956,  30273,  30571,  30852,  31113,  31356,  31580,
    31785,  31971,  32137,  32285,  32412,  32521,  32609,  32678,  32728,
    32757,  32767,  32757,  32728,  32678,  32609,  32521,  32412,  32285,
    32137,  31971,  31785,  31580,  31356,  31113,  30852,  30571,  30273,
    29956,  29621,  29268,  28898,  28510,  28105,  27683,  27245,  26790,
    26319,  25832,  25329,  24811,  24279,  23731,  23170,  22594,  22005,
    21403,  20787,  20159,  19519,  18868,  18204,  17530,  16846,  16151,
    15446,  14732,  14010,  13279,  12539,  11793,  11039,  10278,  9512,
    8739,   7962,   7179,   6393,   5602,   4808,   4011,   3212,   2410,
    1608,   804,    0,      -804,   -1608,  -2410,  -3212,  -4011,  -4808,
    -5602,  -6393,  -7179,  -7962,  -8739,  -9512,  -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530, -18204,
    -18868, -19519, -20159, -20787, -21403, -22005, -22594, -23170, -23731,
    -24279, -24811, -25329, -25832, -26319, -26790, -27245, -27683, -28105,
    -28510, -28898, -29268, -29621, -29956, -30273, -30571, -30852, -31113,
    -31356, -31580, -31785, -31971, -32137, -32285, -32412, -32521, -32609,
    -32678, -32728, -32757, -32767, -32757, -32728, -32678, -32609, -32521,
    -32412, -32285, -32137, -31971, -31785, -31580, -31356, -31113, -30852,
    -30571, -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683,
    -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731, -23170,
    -22594, -22005, -21403, -20787, -20159, -19519, -18868, -18204, -17530,
    -16846, -16151, -15446, -14732, -14010, -13279, -12539, -11793, -11039,
    -10278, -9512,  -8739,  -7962,  -7179,  -6393,  -5602,  -4808,  -4011,
    -3212,  -2410,  -1608,  -804
};

static void put_bit(afsk_mod_t *m, uint8_t b)
{
    if (b)
        m->bits[m->nbits >> 3] |= (uint8_t)(1u << (m->nbits & 7u));
    m->nbits++;
}

static void put_byte(afsk_mod_t *m, uint8_t v, bool stuff, uint8_t *ones)
{
    for (uint8_t i = 0; i < 8u; i++) {
        uint8_t b = (uint8_t)(v & 1u);

        v >>= 1;
        put_bit(m, b);
        if (stuff) {
            if (!b) {
                *ones = 0;
            } else if (++*ones == 5u) {
                put_bit(m, 0);
                *ones = 0;
            }
        }
    }
}

bool afsk_mod_start(afsk_mod_t *m, const uint8_t *frame, uint16_t len,
                    uint8_t flags, int16_t amp)
{
    uint16_t c;
    uint8_t ones = 0;

    if (len + 2u > AX25_FRAME_MAX || flags == 0)
        return false;
    memset(m, 0, sizeof(*m));
    m->amp = amp;
    c = ax25_fcs(frame, len);
    for (uint8_t i = 0; i < flags; i++)
        put_byte(m, 0x7E, false, &ones);
    for (uint16_t i = 0; i < len; i++)
        put_byte(m, frame[i], true, &ones);
    put_byte(m, (uint8_t)c, true, &ones);
    put_byte(m, (uint8_t)(c >> 8), true, &ones);
    for (uint8_t i = 0; i < 3u; i++)
        put_byte(m, 0x7E, false, &ones);
    return true;
}

size_t afsk_mod_fill(afsk_mod_t *m, int16_t *out, size_t n)
{
    size_t w = 0;

    while (w < n && m->pos < m->nbits) {
        if (m->sub == 0) {
            uint8_t b = (uint8_t)((m->bits[m->pos >> 3] >> (m->pos & 7u)) & 1u);

            if (!b)
                m->space = !m->space;
        }
        out[w++] = (int16_t)(((int32_t)sine[m->phase >> 24] * m->amp) >> 15);
        m->phase += m->space ? INC_SPACE : INC_MARK;
        if (++m->sub == SPB) {
            m->sub = 0;
            m->pos++;
        }
    }
    return w;
}
