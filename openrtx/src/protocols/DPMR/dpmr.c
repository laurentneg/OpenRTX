/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/DPMR/dpmr.h"
#include <string.h>
#include "dpmr_tx_pulse.inc"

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

/*
 * --- Transmit, ETSI TS 102 658 ---
 *
 * Bits are kept one a byte (0 or 1) and sent first to last. The field
 * coding follows clauses 6 and 7: CRC, shortened Hamming (12,8) by
 * byte, interleave (12 x 6 for the CCH, 12 x 10 for HI/MI), scrambling
 * by x^9 + x^5 + 1 preset to all ones, restarted for each block. The
 * voice (TCH) is neither interleaved nor scrambled here: the 72 bits of
 * an AMBE+2 frame go out in the DMR order.
 */
static const uint8_t fs1_bytes[6] = { 0x57, 0xff, 0x5f, 0x75, 0xd5, 0x77 };
static const uint8_t fs2_bytes[3] = { 0x5f, 0xf7, 0x7d };
static const uint8_t fs3_bytes[3] = { 0x7d, 0xdf, 0xf5 };

/* Table 6.1, channel codes 0..63 */
static const uint32_t cc_table[64] = {
    0x575F77, 0x577577, 0x57DD75, 0x57F775, 0x55577D, 0x557D7D, 0x55D57F,
    0x55FF7F, 0x5F555F, 0x5F7F5F, 0x5FD75D, 0x5FFD5D, 0x5D5D55, 0x5D7755,
    0x5DDF57, 0x5DF557, 0x775DD7, 0x7777D7, 0x77DFD5, 0x77F5D5, 0x7555DD,
    0x757FDD, 0x75D7DF, 0x75FDDF, 0x7F57FF, 0x7F7DFF, 0x7FD5FD, 0x7FFFFD,
    0x7D5FF5, 0x7D75F5, 0x7DDDF7, 0x7DF7F7, 0xD755F7, 0xD77FF7, 0xD7D7F5,
    0xD7FDF5, 0xD55DFD, 0xD577FD, 0xD5DFFF, 0xD5F5FF, 0xDF5FDF, 0xDF75DF,
    0xDFDDDD, 0xDFF7DD, 0xDD57D5, 0xDD7DD5, 0xDDD5D7, 0xDDFFD7, 0xF75757,
    0xF77D57, 0xF7D555, 0xF7FF55, 0xF55F5D, 0xF5755D, 0xF5DD5F, 0xF5F75F,
    0xFF5D7F, 0xFF777F, 0xFFDF7D, 0xFFF57D, 0xFD5575, 0xFD7F75, 0xFDD777,
    0xFDFD77
};

/* Parity C3..C0 of each data bit X7..X0, table 7.2 */
static const uint8_t hamming_par[8] = {
    0xE, 0x7, 0xA, 0x5, 0xB, 0xC, 0x6, 0x3
};

uint32_t dpmr_ai_id(uint32_t number)
{
    static const uint32_t w[7] = {
        1464100, 146410, 14641, 1331, 121, 11, 1
    };
    uint32_t ai = 0;
    uint32_t div = 1000000;
    unsigned i;

    if (number > 9999999u)
        return number & 0xffffffu;
    for (i = 0; i < 7; i++) {
        ai += ((number / div) % 10u) * w[i];
        div /= 10u;
    }
    return ai;
}

uint32_t dpmr_ai_number(uint32_t ai)
{
    static const uint32_t w[7] = {
        1464100, 146410, 14641, 1331, 121, 11, 1
    };
    uint32_t n = 0;
    unsigned i;

    for (i = 0; i < 7; i++) {
        uint32_t d = ai / w[i];

        ai %= w[i];
        n = n * 10u + (d > 9u ? 0u : d);
    }
    return n;
}

uint8_t dpmr_channel_code(uint32_t freq_hz)
{
    /* 64 x (f mod 0.4 MHz) = (f mod 400 kHz) / 6250 Hz, rounded down:
     * exact in a 12,5 kHz raster, less one half in a 6,25 kHz one. */
    return (uint8_t) (((freq_hz % 400000u) / 6250u) & 63u);
}

static void put_field(uint8_t *bits, unsigned *at, uint32_t value,
                      unsigned len)
{
    while (len > 0) {
        len--;
        bits[(*at)++] = (uint8_t) ((value >> len) & 1u);
    }
}

static void put_bytes(uint8_t *bits, const uint8_t *bytes, unsigned nbits)
{
    unsigned i;

    for (i = 0; i < nbits; i++)
        bits[i] = (uint8_t) ((bytes[i >> 3] >> (7 - (i & 7))) & 1u);
}

/* CRC7 (x^7 + x^3 + 1) or CRC8 (x^8 + x^2 + x + 1), register at zero */
static uint32_t crc_bits(const uint8_t *bits, unsigned n, unsigned width,
                         uint32_t poly)
{
    uint32_t reg = 0;
    uint32_t top = 1u << (width - 1);
    uint32_t mask = (1u << width) - 1u;
    unsigned i;

    for (i = 0; i < n; i++) {
        int fb = ((reg & top) != 0) ^ (bits[i] & 1);

        reg = (reg << 1) & mask;
        if (fb)
            reg ^= poly;
    }
    return reg;
}

/* nbytes bytes of 8 bits in, nbytes blocks of 12 bits out */
static void hamming_encode(const uint8_t *in, unsigned nbytes, uint8_t *out)
{
    unsigned b;
    unsigned i;

    for (b = 0; b < nbytes; b++) {
        uint8_t par = 0;

        for (i = 0; i < 8; i++) {
            out[12 * b + i] = in[8 * b + i];
            if (in[8 * b + i])
                par ^= hamming_par[i];
        }
        for (i = 0; i < 4; i++)
            out[12 * b + 8 + i] = (uint8_t) ((par >> (3 - i)) & 1u);
    }
}

/* Written by columns of 12, read by rows (tables 7.3 and 7.4) */
static void interleave(const uint8_t *in, unsigned cols, uint8_t *out)
{
    unsigned i;

    for (i = 0; i < 12u * cols; i++)
        out[i] = in[12u * (i % cols) + i / cols];
}

static void scramble(uint8_t *bits, unsigned n)
{
    uint16_t s = 0x1ff;     /* S1..S9, S1 in bit 0 */
    unsigned i;

    for (i = 0; i < n; i++) {
        uint16_t out = s & 1u;

        bits[i] ^= (uint8_t) out;
        s = (uint16_t) ((s >> 1) | ((out ^ ((s >> 4) & 1u)) << 8));
    }
}

static size_t to_dibits(const uint8_t *bits, unsigned nbits, uint8_t *dibits)
{
    unsigned i;

    for (i = 0; i + 1 < nbits; i += 2)
        dibits[i / 2] = (uint8_t) ((bits[i] << 1) | bits[i + 1]);
    return nbits / 2;
}

/* HI0/HI1 or the CCH: data plus CRC, Hamming, interleave, scramble */
static void code_block(const uint8_t *data, unsigned nbytes, uint8_t *out)
{
    uint8_t coded[120];

    hamming_encode(data, nbytes, coded);
    interleave(coded, nbytes, out);
    scramble(out, 12u * nbytes);
}

static size_t put_cc(uint8_t cc, uint8_t *dibits)
{
    uint8_t bits[24];
    uint8_t bytes[3];
    uint32_t code = cc_table[cc & 63u];

    bytes[0] = (uint8_t) (code >> 16);
    bytes[1] = (uint8_t) (code >> 8);
    bytes[2] = (uint8_t) code;
    put_bytes(bits, bytes, 24);
    return to_dibits(bits, 24, dibits);
}

size_t dpmr_tx_header(uint32_t called, uint32_t own, uint8_t cc,
                      unsigned preamble_bits, uint8_t *dibits)
{
    uint8_t data[80];
    uint8_t bits[120];
    unsigned at = 0;
    size_t n = 0;
    unsigned i;

    if (preamble_bits < DPMR_PREAMBLE_MIN)
        preamble_bits = DPMR_PREAMBLE_MIN;
    preamble_bits &= ~7u;
    /* Preamble 5F 5F ..., then FS1 */
    for (i = 0; i < preamble_bits / 2; i++)
        dibits[n++] = (uint8_t) ((i & 3u) < 2u ? 1u : 3u);
    put_bytes(bits, fs1_bytes, 48);
    n += to_dibits(bits, 48, dibits + n);

    /* Communications_Start header, table 5.4 */
    put_field(data, &at, 0, 4);                 /* MT */
    put_field(data, &at, called & 0xffffffu, 24);
    put_field(data, &at, own & 0xffffffu, 24);
    put_field(data, &at, 0, 3);                 /* M: voice */
    put_field(data, &at, 0, 2);                 /* V: standard */
    put_field(data, &at, 1, 2);                 /* F: peer to peer */
    put_field(data, &at, 0, 1);                 /* EP */
    put_field(data, &at, 0, 1);                 /* PM */
    put_field(data, &at, 0, 3);                 /* MI_TYPE */
    put_field(data, &at, 0, 8);                 /* MI_DET */
    put_field(data, &at, crc_bits(data, 72, 8, 0x07), 8);
    code_block(data, 10, bits);

    /* HI0, channel code, HI1 (a copy) */
    n += to_dibits(bits, 120, dibits + n);
    n += put_cc(cc, dibits + n);
    n += to_dibits(bits, 120, dibits + n);
    return n;
}

void dpmr_tx_payload(unsigned fn, uint32_t called, uint32_t own, uint8_t cc,
                     const uint8_t tch[4][9],
                     uint8_t dibits[DPMR_SYMS_FRAME])
{
    uint8_t data[48];
    uint8_t bits[72];
    uint32_t id = (fn & 2u) ? own : called;
    unsigned at = 0;
    size_t n = 0;
    unsigned v;

    fn &= 3u;
    if ((fn & 1u) == 0) {
        put_bytes(bits, fs2_bytes, 24);
        n += to_dibits(bits, 24, dibits);
    } else {
        n += put_cc(cc, dibits);
    }

    /* CCH, tables 5.5 to 5.8 */
    put_field(data, &at, fn, 2);
    put_field(data, &at, (fn & 1u) ? (id & 0xfffu) : ((id >> 12) & 0xfffu),
              12);
    put_field(data, &at, 0, 3);                 /* M: voice */
    put_field(data, &at, 0, 2);                 /* V */
    put_field(data, &at, 1, 2);                 /* F: peer to peer */
    put_field(data, &at, 0, 1);                 /* EP */
    put_field(data, &at, 0, 1);                 /* RSVD */
    put_field(data, &at, 0, 18);                /* SLD */
    put_field(data, &at, crc_bits(data, 41, 7, 0x09), 7);
    code_block(data, 6, bits);
    n += to_dibits(bits, 72, dibits + n);

    for (v = 0; v < 4; v++) {
        put_bytes(bits, tch[v], 72);
        n += to_dibits(bits, 72, dibits + n);
    }
}

void dpmr_tx_end(uint8_t dibits[DPMR_SYMS_END])
{
    uint8_t data[24];
    uint8_t coded[36];
    uint8_t bits[36];
    unsigned at = 0;
    size_t n;

    put_bytes(bits, fs3_bytes, 24);
    n = to_dibits(bits, 24, dibits);
    put_field(data, &at, 0, 2);                 /* ET: normal end */
    put_field(data, &at, 0, 2);                 /* ARQ */
    put_field(data, &at, 0, 4);                 /* Tx_WAIT */
    put_field(data, &at, 0, 5);                 /* STAT */
    put_field(data, &at, 0, 4);                 /* RSVD */
    put_field(data, &at, crc_bits(data, 17, 7, 0x09), 7);
    /* Three Hamming blocks, no interleave; END1 repeats END0 */
    hamming_encode(data, 3, coded);
    memcpy(bits, coded, sizeof(bits));
    scramble(bits, 36);
    n += to_dibits(bits, 36, dibits + n);
    to_dibits(bits, 36, dibits + n);
}


const int16_t *dpmr_tx_pulse_rows(void)
{
    return &dpmr_tx_pulse[0][0];
}
