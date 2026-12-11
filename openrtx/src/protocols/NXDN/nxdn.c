/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/NXDN/nxdn.h"
/*
 * SACCH (structure and RAN in the first byte, CRC-6 poly 0x27) and the
 * PN9 scrambler (seed 0xE4, XOR on the first bit of each dibit after the
 * frame sync) match the UV-32DM frame layer. Voice on air is four 72-bit
 * codewords, assembled by dv_link.
 */
#include <stdlib.h>
#include <string.h>

/* Frame sync, top 20 bits of CD F5 90. */
static const uint8_t fsw_bytes[3] = { 0xcd, 0xf5, 0x90 };

static const unsigned puncture_at[12] = {
    5, 11, 17, 23, 29, 35, 41, 47, 53, 59, 65, 71
};

static const unsigned interleave[60] = {
    0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55,
    1, 6, 11, 16, 21, 26, 31, 36, 41, 46, 51, 56,
    2, 7, 12, 17, 22, 27, 32, 37, 42, 47, 52, 57,
    3, 8, 13, 18, 23, 28, 33, 38, 43, 48, 53, 58,
    4, 9, 14, 19, 24, 29, 34, 39, 44, 49, 54, 59
};

static const uint8_t branch1[8] = { 0, 0, 0, 0, 2, 2, 2, 2 };
static const uint8_t branch2[8] = { 0, 2, 2, 0, 0, 2, 2, 0 };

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

static uint8_t crc6(const uint8_t *in, unsigned length)
{
    uint8_t crc = 0x3f;
    unsigned i;

    for (i = 0; i < length; i++) {
        int b1 = bit_get(in, i);
        int b2 = (crc & 0x20) != 0;

        crc = (uint8_t) (crc << 1);
        if (b1 ^ b2)
            crc ^= 0x27;
    }
    return (uint8_t) (crc & 0x3f);
}

static void crc6_write(uint8_t *buf, unsigned length)
{
    uint8_t crc = crc6(buf, length);
    unsigned i;

    for (i = 0; i < 6; i++)
        bit_set(buf, length + i, (crc & (1u << (5 - i))) != 0);
}

static int crc6_ok(const uint8_t *buf, unsigned length)
{
    uint8_t crc = crc6(buf, length);
    unsigned i;

    for (i = 0; i < 6; i++) {
        int want = (crc & (1u << (5 - i))) != 0;

        if (bit_get(buf, length + i) != want)
            return 0;
    }
    return 1;
}

/* Even parity of the RF channel type and the functional channel type. */
static int lich_parity_bit(uint8_t lich)
{
    uint8_t n = (uint8_t) ((lich >> 4) & 0x0f);

    n ^= (uint8_t) (n >> 2);
    n ^= (uint8_t) (n >> 1);
    return n & 1;
}

static void conv_encode(const uint8_t *in, uint8_t *out, unsigned nbits)
{
    uint8_t d1 = 0, d2 = 0, d3 = 0, d4 = 0;
    unsigned i;
    unsigned k = 0;

    memset(out, 0, 9);
    for (i = 0; i < nbits; i++) {
        uint8_t d = bit_get(in, i) ? 1 : 0;
        uint8_t g1 = (uint8_t) ((d + d3 + d4) & 1);
        uint8_t g2 = (uint8_t) ((d + d1 + d2 + d4) & 1);

        d4 = d3;
        d3 = d2;
        d2 = d1;
        d1 = d;
        bit_set(out, k++, g1);
        bit_set(out, k++, g2);
    }
}

static uint16_t vit_old[16];
static uint64_t vit_dec[96];   /* SACCH 40 steps, FACCH1 96 */

static void vit_start(void)
{
    memset(vit_old, 0, sizeof(vit_old));
}

static void vit_pair(unsigned step, uint8_t s0, uint8_t s1)
{
    uint16_t temp[16];
    uint64_t dec = 0;
    unsigned i;

    for (i = 0; i < 8; i++) {
        unsigned j = i * 2;
        uint16_t metric = (uint16_t) (abs((int) branch1[i] - (int) s0) +
                                      abs((int) branch2[i] - (int) s1));
        uint16_t a = (uint16_t) (vit_old[i] + metric);
        uint16_t b = (uint16_t) (vit_old[i + 8] + (4 - metric));
        uint8_t d0 = (a >= b) ? 1 : 0;

        temp[j] = d0 ? b : a;
        a = (uint16_t) (vit_old[i] + (4 - metric));
        b = (uint16_t) (vit_old[i + 8] + metric);
        {
            uint8_t d1 = (a >= b) ? 1 : 0;

            temp[j + 1] = d1 ? b : a;
            dec |= ((uint64_t) d1 << (j + 1)) | ((uint64_t) d0 << j);
        }
    }
    vit_dec[step] = dec;
    memcpy(vit_old, temp, sizeof(temp));
}

static void vit_chain(uint8_t *out, unsigned nbits, unsigned steps)
{
    uint32_t state = 0;
    unsigned left = nbits;
    unsigned step = steps;

    memset(out, 0, (nbits + 7u) / 8u);
    while (left-- > 0) {
        uint32_t i;
        uint8_t bit;

        step--;
        i = state >> 4;
        bit = (uint8_t) ((vit_dec[step] >> i) & 1u);
        state = (bit << 7) | (state >> 1);
        bit_set(out, left, bit);
    }
}

static void sacch_encode(uint8_t *frame, const uint8_t data[5])
{
    uint8_t coded[9];
    uint8_t punct[8];
    unsigned n = 0;
    unsigned index = 0;
    unsigned i;

    conv_encode(data, coded, 36);
    memset(punct, 0, sizeof(punct));
    for (i = 0; i < 72; i++) {
        if (index < 12 && i == puncture_at[index]) {
            index++;
            continue;
        }
        bit_set(punct, n++, bit_get(coded, i));
    }
    for (i = 0; i < 60; i++) {
        unsigned at = interleave[i] + NXDN_FSW_BITS + 16;

        bit_set(frame, at, bit_get(punct, i));
    }
}

static int sacch_decode(const uint8_t *frame, uint8_t data[5])
{
    uint8_t punct[8];
    uint8_t sym[80];
    unsigned n = 0;
    unsigned index = 0;
    unsigned r = 0;
    unsigned i;

    memset(punct, 0, sizeof(punct));
    for (i = 0; i < 60; i++) {
        unsigned at = interleave[i] + NXDN_FSW_BITS + 16;

        bit_set(punct, i, bit_get(frame, at));
    }

    memset(sym, 0, sizeof(sym));
    for (i = 0; i < 60; i++) {
        if (index < 12 && n == puncture_at[index]) {
            sym[n++] = 1;
            index++;
        }
        sym[n++] = bit_get(punct, r++) ? 2 : 0;
    }
    while (n < 80)
        sym[n++] = 0;

    vit_start();
    for (i = 0; i < 40; i++)
        vit_pair(i, sym[2 * i], sym[2 * i + 1]);
    vit_chain(data, 36, 40);
    return crc6_ok(data, 26);
}

size_t nxdn_sync_dibits(uint8_t *dibits)
{
    unsigned i;

    for (i = 0; i < 10; i++) {
        int b0 = bit_get(fsw_bytes, 2 * i);
        int b1 = bit_get(fsw_bytes, 2 * i + 1);

        dibits[i] = (uint8_t) ((b0 << 1) | b1);
    }
    return 10;
}

static void lich_write(uint8_t *frame, uint8_t lich)
{
    unsigned i;

    if (lich_parity_bit(lich))
        lich = (uint8_t) (lich | 0x01);
    else
        lich = (uint8_t) (lich & 0xfe);

    for (i = 0; i < 8; i++) {
        bit_set(frame, NXDN_FSW_BITS + 2 * i, bit_get(&lich, i));
        bit_set(frame, NXDN_FSW_BITS + 2 * i + 1, 1);
    }
}

static int lich_read(const uint8_t *frame, uint8_t *lich)
{
    uint8_t v = 0;
    unsigned i;

    for (i = 0; i < 8; i++)
        bit_set(&v, i, bit_get(frame, NXDN_FSW_BITS + 2 * i));
    *lich = v;
    return lich_parity_bit(v) == ((v & 0x01) != 0);
}

int nxdn_frame_encode(const nxdn_frame_t *frame, uint8_t out[48])
{
    uint8_t sacch[5];
    uint8_t lich;
    unsigned i;

    if (frame == NULL || out == NULL)
        return -1;

    memset(out, 0, 48);
    for (i = 0; i < NXDN_FSW_BITS; i++)
        bit_set(out, i, bit_get(fsw_bytes, i));

    lich = (uint8_t) (((frame->rfct & 3) << 6) |
                      ((frame->fct & 3) << 4) |
                      ((frame->option & 3) << 2) |
                      ((frame->direction & 1) << 1));
    lich_write(out, lich);

    memset(sacch, 0, sizeof(sacch));
    sacch[0] = (uint8_t) (((frame->structure & 3) << 6) |
                          (frame->ran & 0x3f));
    for (i = 0; i < 18; i++)
        bit_set(sacch, 8 + i, bit_get(frame->payload, i));
    crc6_write(sacch, 26);
    sacch_encode(out, sacch);

    for (i = 0; i < NXDN_VOICE_BITS; i++)
        bit_set(out, 96 + i, bit_get(frame->voice, i));
    return 0;
}

int nxdn_frame_decode(const uint8_t in[48], nxdn_frame_t *frame)
{
    uint8_t sacch[5];
    uint8_t lich;
    unsigned i;

    if (in == NULL || frame == NULL)
        return -1;
    for (i = 0; i < NXDN_FSW_BITS; i++) {
        if (bit_get(in, i) != bit_get(fsw_bytes, i))
            return -1;
    }
    if (!lich_read(in, &lich))
        return -1;
    if (!sacch_decode(in, sacch))
        return -1;

    memset(frame, 0, sizeof(*frame));
    frame->rfct = (uint8_t) ((lich >> 6) & 3);
    frame->fct = (uint8_t) ((lich >> 4) & 3);
    frame->option = (uint8_t) ((lich >> 2) & 3);
    frame->direction = (uint8_t) ((lich >> 1) & 1);
    frame->ran = (uint8_t) (sacch[0] & 0x3f);
    frame->structure = (uint8_t) ((sacch[0] >> 6) & 3);
    for (i = 0; i < 18; i++)
        bit_set(frame->payload, i, bit_get(sacch, 8 + i));
    for (i = 0; i < NXDN_VOICE_BITS; i++)
        bit_set(frame->voice, i, bit_get(in, 96 + i));
    return 0;
}

static uint16_t crc12(const uint8_t *in, unsigned length)
{
    uint16_t crc = 0x0fff;
    unsigned i;

    for (i = 0; i < length; i++) {
        int b1 = bit_get(in, i);
        int hi = (crc & 0x0800) != 0;

        crc = (uint16_t) ((crc << 1) & 0x0fff);
        if (b1 ^ hi)
            crc ^= 0x080f;
    }
    return crc;
}

/* 144 kept bits of one FACCH1, interleaved 16 by 9. */
static unsigned facch_at(unsigned i)
{
    return (i % 16u) * 9u + i / 16u;
}

static void facch1_put(uint8_t *frame, const uint8_t *l3,
                       unsigned which)
{
    uint8_t in[12];
    uint8_t coded[24];
    uint8_t punct[18];
    uint16_t c;
    unsigned i;
    unsigned n = 0;
    unsigned base;

    memset(in, 0, sizeof(in));
    memset(coded, 0, sizeof(coded));
    memcpy(in, l3, 10);
    c = crc12(in, 80);
    for (i = 0; i < 12; i++)
        bit_set(in, 80 + i, ((c >> (11 - i)) & 1) != 0);
    conv_encode(in, coded, 96);
    memset(punct, 0, sizeof(punct));
    for (i = 0; i < 192; i++) {
        if ((i % 4u) == 1u)
            continue;
        bit_set(punct, n++, bit_get(coded, i));
    }
    base = 96u + which * 144u;
    for (i = 0; i < 144; i++)
        bit_set(frame, base + facch_at(i), bit_get(punct, i));
}

/*
 * One FACCH1 half of a frame back to its 80-bit layer 3 message: the
 * inverse of facch1_put (de-interleave, depuncture, Viterbi), checked
 * with its CRC-12.
 */
static int facch1_get(const uint8_t *frame, unsigned which, uint8_t l3[10])
{
    uint8_t punct[18];
    uint8_t sym[192];
    uint8_t out[12];
    uint16_t c = 0;
    unsigned base = 96u + which * 144u;
    unsigned n = 0;
    unsigned i;

    memset(punct, 0, sizeof(punct));
    for (i = 0; i < 144; i++)
        bit_set(punct, i, bit_get(frame, base + facch_at(i)));
    for (i = 0; i < 192; i++) {
        if ((i % 4u) == 1u)
            sym[i] = 1;                         /* punctured: erasure */
        else
            sym[i] = bit_get(punct, n++) ? 2 : 0;
    }
    vit_start();
    for (i = 0; i < 96; i++)
        vit_pair(i, sym[2 * i], sym[2 * i + 1]);
    /* The traceback lags four steps: the last four are the zero tail. */
    memset(out, 0, sizeof(out));
    vit_chain(out, 92, 96);
    for (i = 0; i < 12; i++)
        c = (uint16_t) ((c << 1) | (bit_get(out, 80 + i) ? 1u : 0u));
    if (crc12(out, 80) != c)
        return -1;
    memcpy(l3, out, 10);
    return 0;
}

int nxdn_facch1_decode(const uint8_t in[48], uint8_t l3[10])
{
    uint8_t lich;

    if (in == NULL || l3 == NULL || !lich_read(in, &lich))
        return -1;
    /* Option 3 is four voice slots: no FACCH1 in that frame. */
    if (((lich >> 2) & 3) == 3)
        return -1;
    if (facch1_get(in, 0, l3) == 0)
        return 0;
    return facch1_get(in, 1, l3);
}

int nxdn_header_encode(uint8_t ran, uint16_t src, uint16_t dst,
                       int release, uint8_t out[48])
{
    uint8_t sacch[5];
    uint8_t l3[10];
    uint8_t lich;
    uint32_t idle;
    unsigned i;

    if (out == NULL)
        return -1;

    memset(out, 0, 48);
    for (i = 0; i < NXDN_FSW_BITS; i++)
        bit_set(out, i, bit_get(fsw_bytes, i));

    /* RDCH, non-superframe SACCH, both payload halves stolen. */
    lich = (uint8_t) (2u << 6);
    lich_write(out, lich);

    memset(sacch, 0, sizeof(sacch));
    sacch[0] = (uint8_t) (ran & 0x3f);
    idle = 0x10u << 10;
    for (i = 0; i < 18; i++)
        bit_set(sacch, 8 + i, ((idle >> (17u - i)) & 1u) != 0);
    crc6_write(sacch, 26);
    sacch_encode(out, sacch);

    memset(l3, 0, sizeof(l3));
    l3[0] = release ? 0x08 : 0x01;
    l3[2] = (uint8_t) (1u << 5);
    l3[3] = (uint8_t) (src >> 8);
    l3[4] = (uint8_t) src;
    l3[5] = (uint8_t) (dst >> 8);
    l3[6] = (uint8_t) dst;
    facch1_put(out, l3, 0);
    facch1_put(out, l3, 1);
    return 0;
}

void nxdn_bits_to_dibits(const uint8_t in[48], uint8_t dibits[192])
{
    unsigned i;

    for (i = 0; i < 192; i++) {
        int b0 = bit_get(in, 2 * i);
        int b1 = bit_get(in, 2 * i + 1);

        dibits[i] = (uint8_t) ((b0 << 1) | b1);
    }
}

void nxdn_pn_dibits(uint8_t dibits[192])
{
    uint16_t lfsr = 0x00e4;
    unsigned i;

    if (dibits == NULL)
        return;

    /* 182 dibits after the frame sync. Seed 0xE4, taps 0 and 4. */
    for (i = 0; i < 182; i++) {
        uint16_t bit = (uint16_t) (lfsr & 1u);
        uint16_t fb = (uint16_t) (((lfsr >> 4) ^ lfsr) & 1u);

        lfsr = (uint16_t) ((lfsr >> 1) | (fb << 8));
        if (bit)
            dibits[10 + i] = (uint8_t) ((dibits[10 + i] ^ 0x2) & 3u);
    }
}

void nxdn_dibits_to_bits(const uint8_t dibits[192], uint8_t out[48])
{
    unsigned i;

    memset(out, 0, 48);
    for (i = 0; i < 192; i++) {
        bit_set(out, 2 * i, (dibits[i] >> 1) & 1);
        bit_set(out, 2 * i + 1, dibits[i] & 1);
    }
}
