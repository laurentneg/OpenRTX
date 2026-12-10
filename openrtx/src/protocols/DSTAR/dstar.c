/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/DSTAR/dstar.h"
#include <string.h>

/*
 * On-air header: CRC-16, K=3 rate-1/2 convolutional code, the 24-step
 * interleaver used by the JARL radio header, then the 720-bit scrambler.
 * Slow data uses the first 24 bits of that same scrambler.
 * The UV-32DM tree has callsign storage only, no D-STAR modem, so this
 * header stays on the JARL layout. Voice bits are decoded in dv_link.
 */
static const uint8_t scramble_tab[90] = {
    0x0e, 0xf2, 0xc9, 0x02, 0x26, 0x2e, 0xb6, 0x0c, 0xd4, 0xe7,
    0xb4, 0x2a, 0xfa, 0x51, 0xb8, 0xfe, 0x1d, 0xe5, 0x92, 0x04,
    0x4c, 0x5d, 0x6c, 0x19, 0xa9, 0xcf, 0x68, 0x55, 0xf4, 0xa3,
    0x71, 0xfc, 0x3b, 0xcb, 0x24, 0x08, 0x98, 0xba, 0xd8, 0x33,
    0x53, 0x9e, 0xd0, 0xab, 0xe9, 0x46, 0xe3, 0xf8, 0x77, 0x96,
    0x48, 0x11, 0x31, 0x75, 0xb0, 0x66, 0xa7, 0x3d, 0xa1, 0x57,
    0xd2, 0x8d, 0xc7, 0xf0, 0xef, 0x2c, 0x90, 0x22, 0x62, 0xeb,
    0x60, 0xcd, 0x4e, 0x7b, 0x42, 0xaf, 0xa5, 0x1b, 0x8f, 0xe1,
    0xde, 0x59, 0x20, 0x44, 0xc5, 0xd6, 0xc1, 0x9a, 0x9c, 0xf6,
};

static const uint8_t frame_sync[DSTAR_FS_BITS] = {
    1, 1, 1, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0
};

static int tab_bit(unsigned i)
{
    return (scramble_tab[i >> 3] >> (7 - (i & 7))) & 1;
}

static uint16_t crc16(const uint8_t *data, unsigned length)
{
    uint16_t crc = 0xffff;
    unsigned i;

    for (i = 0; i < length; i++) {
        int b;

        crc ^= data[i];
        for (b = 0; b < 8; b++) {
            if (crc & 1)
                crc = (uint16_t) ((crc >> 1) ^ 0x8408);
            else
                crc >>= 1;
        }
    }
    return (uint16_t) (crc ^ 0xffff);
}

static void conv_bit(uint8_t bit, uint8_t *state, uint8_t *o1, uint8_t *o0)
{
    uint8_t s = *state;

    if (bit == 0) {
        if (s == 0)      { *o1 = 0; *o0 = 0; *state = 0; }
        else if (s == 1) { *o1 = 1; *o0 = 0; *state = 2; }
        else if (s == 2) { *o1 = 1; *o0 = 1; *state = 0; }
        else             { *o1 = 0; *o0 = 1; *state = 2; }
    } else {
        if (s == 0)      { *o1 = 1; *o0 = 1; *state = 1; }
        else if (s == 1) { *o1 = 0; *o0 = 1; *state = 3; }
        else if (s == 2) { *o1 = 0; *o0 = 0; *state = 1; }
        else             { *o1 = 1; *o0 = 0; *state = 3; }
    }
}

static void interleave(const uint8_t *conv, uint8_t *air)
{
    int k = 0;
    int i;

    for (i = 0; i < DSTAR_HDR_BITS; i++) {
        air[i] = conv[k];
        k += 24;
        if (k >= 672)
            k -= 671;
        else if (k >= 660)
            k -= 647;
    }
}

static void deinterleave(const uint8_t *air, uint8_t *conv)
{
    int k = 0;
    int i;

    for (i = 0; i < DSTAR_HDR_BITS; i++) {
        conv[k] = air[i];
        k += 24;
        if (k >= 672)
            k -= 671;
        else if (k >= 660)
            k -= 647;
    }
}

static void scramble(uint8_t *bits)
{
    int i;

    for (i = 0; i < DSTAR_HDR_BITS; i++)
        bits[i] = (uint8_t) (bits[i] ^ tab_bit((unsigned) i));
}

/* Path memory for one header. Not re-entered. */
static uint8_t path_mem[4][330];

static void viterbi(const uint8_t *coded, uint8_t *out)
{
    uint16_t metric[4] = { 0, 0, 0, 0 };
    int n;

    memset(path_mem, 0, sizeof(path_mem));

    for (n = 0; n < 330; n++) {
        uint8_t d1 = coded[2 * n] ? 1 : 0;
        uint8_t d0 = coded[2 * n + 1] ? 1 : 0;
        uint8_t mtab[8];
        uint16_t next[4];
        int s;

        mtab[0] = (uint8_t) ((d1 ^ 0) + (d0 ^ 0));
        mtab[1] = (uint8_t) ((d1 ^ 1) + (d0 ^ 1));
        mtab[2] = (uint8_t) ((d1 ^ 1) + (d0 ^ 0));
        mtab[3] = (uint8_t) ((d1 ^ 0) + (d0 ^ 1));
        mtab[4] = (uint8_t) ((d1 ^ 1) + (d0 ^ 1));
        mtab[5] = (uint8_t) ((d1 ^ 0) + (d0 ^ 0));
        mtab[6] = (uint8_t) ((d1 ^ 0) + (d0 ^ 1));
        mtab[7] = (uint8_t) ((d1 ^ 1) + (d0 ^ 0));

        for (s = 0; s < 4; s++) {
            uint16_t ma;
            uint16_t mb;

            /*
             * Present state s comes from the upper predecessor when that
             * branch is cheaper. The pairs match the K=3 code.
             */
            if (s == 0) {
                ma = (uint16_t) (metric[0] + mtab[0]);
                mb = (uint16_t) (metric[2] + mtab[4]);
            } else if (s == 1) {
                ma = (uint16_t) (metric[0] + mtab[1]);
                mb = (uint16_t) (metric[2] + mtab[5]);
            } else if (s == 2) {
                ma = (uint16_t) (metric[1] + mtab[2]);
                mb = (uint16_t) (metric[3] + mtab[6]);
            } else {
                ma = (uint16_t) (metric[1] + mtab[3]);
                mb = (uint16_t) (metric[3] + mtab[7]);
            }
            if (ma < mb) {
                path_mem[s][n] = 0;
                next[s] = ma;
            } else {
                path_mem[s][n] = 1;
                next[s] = mb;
            }
        }
        memcpy(metric, next, sizeof(next));
    }

    {
        int state = 0;
        int loop;

        for (loop = 329; loop >= 0; loop--) {
            int bit;
            int mem = path_mem[state][loop];

            if (state == 0) {
                bit = 0;
                state = mem ? 2 : 0;
            } else if (state == 1) {
                bit = 1;
                state = mem ? 2 : 0;
            } else if (state == 2) {
                bit = 0;
                state = mem ? 3 : 1;
            } else {
                bit = 1;
                state = mem ? 3 : 1;
            }
            out[loop] = (uint8_t) bit;
        }
    }
}

static void bits_from_bytes(const uint8_t *bytes, unsigned nbytes,
                            uint8_t *bits)
{
    unsigned i;

    for (i = 0; i < nbytes * 8; i++)
        bits[i] = (uint8_t) ((bytes[i >> 3] >> (i & 7)) & 1);
}

static void bytes_from_bits(const uint8_t *bits, unsigned nbytes,
                            uint8_t *bytes)
{
    unsigned i;

    memset(bytes, 0, nbytes);
    for (i = 0; i < nbytes * 8; i++) {
        if (bits[i])
            bytes[i >> 3] = (uint8_t) (bytes[i >> 3] | (1u << (i & 7)));
    }
}

static void copy_field(char *dst, const uint8_t *src, unsigned n)
{
    memcpy(dst, src, n);
}

void dstar_header_pack(const dstar_header_t *hdr, uint8_t raw[41])
{
    uint16_t crc;

    memset(raw, ' ', 41);
    memcpy(raw, hdr->flags, 3);
    memcpy(raw + 3, hdr->rpt2, 8);
    memcpy(raw + 11, hdr->rpt1, 8);
    memcpy(raw + 19, hdr->ur, 8);
    memcpy(raw + 27, hdr->my, 8);
    memcpy(raw + 35, hdr->sfx, 4);
    crc = crc16(raw, 39);
    raw[39] = (uint8_t) crc;
    raw[40] = (uint8_t) (crc >> 8);
}

size_t dstar_sync_bits(uint8_t *bits)
{
    unsigned i;

    for (i = 0; i < 32; i++)
        bits[i] = (uint8_t) (1 - (i & 1));
    memcpy(bits + 32, frame_sync, DSTAR_FS_BITS);
    return DSTAR_SYNC_BITS;
}

int dstar_header_encode(const dstar_header_t *hdr, uint8_t out[DSTAR_HDR_BITS])
{
    uint8_t raw[41];
    uint8_t info[330];
    uint8_t coded[660];
    uint8_t state = 0;
    unsigned i;

    if (hdr == NULL || out == NULL)
        return -1;

    dstar_header_pack(hdr, raw);
    memcpy(raw, hdr->flags, 3);
    memcpy(raw + 3, hdr->rpt2, 8);
    memcpy(raw + 11, hdr->rpt1, 8);
    memcpy(raw + 19, hdr->ur, 8);
    memcpy(raw + 27, hdr->my, 8);
    memset(info, 0, sizeof(info));
    bits_from_bytes(raw, 41, info);

    for (i = 0; i < 330; i++) {
        uint8_t o1, o0;

        conv_bit(info[i], &state, &o1, &o0);
        coded[2 * i] = o1;
        coded[2 * i + 1] = o0;
    }
    interleave(coded, out);
    scramble(out);
    return 0;
}

int dstar_header_decode(const uint8_t in[DSTAR_HDR_BITS], dstar_header_t *hdr)
{
    uint8_t air[660];
    uint8_t coded[660];
    uint8_t info[330];
    uint8_t raw[41];

    if (in == NULL || hdr == NULL)
        return -1;

    memcpy(air, in, sizeof(air));
    scramble(air);
    deinterleave(air, coded);
    viterbi(coded, info);
    bytes_from_bits(info, 41, raw);
    return dstar_header_unpack(raw, hdr);
}

int dstar_header_unpack(const uint8_t raw[41], dstar_header_t *hdr)
{
    uint16_t got;
    uint16_t expect;

    if (raw == NULL || hdr == NULL)
        return -1;
    memset(hdr, 0, sizeof(*hdr));
    memcpy(hdr->flags, raw, 3);
    copy_field(hdr->rpt2, raw + 3, 8);
    copy_field(hdr->rpt1, raw + 11, 8);
    copy_field(hdr->ur, raw + 19, 8);
    copy_field(hdr->my, raw + 27, 8);
    copy_field(hdr->sfx, raw + 35, 4);

    got = (uint16_t) (raw[39] | (raw[40] << 8));
    expect = crc16(raw, 39);
    return (got == expect) ? 0 : -1;
}

void dstar_slow_encode(const char msg[20], uint8_t frames[10][3])
{
    unsigned i;

    for (i = 0; i < 10; i++) {
        frames[i][0] = (uint8_t) (0x40 | i);
        frames[i][1] = (uint8_t) (msg ? msg[2 * i] : ' ');
        frames[i][2] = (uint8_t) (msg ? msg[2 * i + 1] : ' ');
        frames[i][0] ^= scramble_tab[0];
        frames[i][1] ^= scramble_tab[1];
        frames[i][2] ^= scramble_tab[2];
    }
}

int dstar_slow_decode(const uint8_t frames[10][3], char msg[20])
{
    unsigned i;

    if (frames == NULL || msg == NULL)
        return -1;

    for (i = 0; i < 10; i++) {
        uint8_t b0 = (uint8_t) (frames[i][0] ^ scramble_tab[0]);
        uint8_t b1 = (uint8_t) (frames[i][1] ^ scramble_tab[1]);
        uint8_t b2 = (uint8_t) (frames[i][2] ^ scramble_tab[2]);

        if (b0 != (uint8_t) (0x40 | i))
            return -1;
        msg[2 * i] = (char) b1;
        msg[2 * i + 1] = (char) b2;
    }
    return 0;
}
