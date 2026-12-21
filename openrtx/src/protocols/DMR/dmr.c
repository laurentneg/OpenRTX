/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/DMR/dmr.h"
#include <string.h>

/* Sync words, 48 bits, in the order of enum dmr_sync. */
static const uint64_t sync_words[DMR_SYNC_COUNT] = {
    0,
    0x755FD7DF75F7ull,  /* BS voice */
    0xDFF57D75DF5Dull,  /* BS data */
    0x7F7D5DD57DFDull,  /* MS voice */
    0xD5D7F77FD757ull,  /* MS data */
    0x5D577F7757FFull,  /* direct TS1 voice */
    0xF7FDD5DDFD55ull,  /* direct TS1 data */
    0x7DFFD5F55D5Full,  /* direct TS2 voice */
    0xD7557F5FF7F5ull,  /* direct TS2 data */
};

static int popcount64(uint64_t v)
{
    int n = 0;

    while (v != 0) {
        v &= v - 1;
        n++;
    }
    return n;
}

static int popcount32(uint32_t v)
{
    return popcount64(v);
}

int dmr_sync_match(const uint8_t *d, int max_err, int *err)
{
    uint64_t w = 0;
    int best = DMR_SYNC_NONE;
    int best_err = max_err + 1;
    int i;

    for (i = 0; i < DMR_SYNC_DIBITS; i++)
        w = (w << 2) | (d[i] & 3u);
    for (i = 1; i < DMR_SYNC_COUNT; i++) {
        int e = popcount64(w ^ sync_words[i]);

        if (e < best_err) {
            best_err = e;
            best = i;
        }
    }
    if (err != NULL)
        *err = (best != DMR_SYNC_NONE) ? best_err : 48;
    return best;
}

void dmr_sync_put(uint8_t *burst, int type)
{
    int i;

    if (type <= DMR_SYNC_NONE || type >= DMR_SYNC_COUNT)
        return;
    for (i = 0; i < 48; i++)
        burst[108 + i] = (uint8_t) ((sync_words[type] >> (47 - i)) & 1u);
}

int dmr_cach_slot(const uint8_t *d)
{
    uint8_t b[24];
    unsigned at, tc, ls1, ls0;
    unsigned i;

    for (i = 0; i < 12; i++) {
        b[2 * i] = (uint8_t) ((d[i] >> 1) & 1u);
        b[2 * i + 1] = (uint8_t) (d[i] & 1u);
    }
    /* TACT: AT, TC, LCSS and Hamming(7,4) parity, spread in the CACH */
    at = b[0];
    tc = b[4];
    ls1 = b[8];
    ls0 = b[12];
    if (b[14] != (at ^ tc ^ ls1) || b[18] != (tc ^ ls1 ^ ls0) ||
        b[22] != (at ^ tc ^ ls0))
        return -1;
    return (int) tc;
}

void dmr_cach_put(uint8_t *d, int slot)
{
    /* AT busy, TC, LCSS 0, Hamming(7,4) parity: high bits all */
    static const uint8_t pos[7] = { 0, 2, 4, 6, 7, 9, 11 };
    const unsigned tc = slot ? 1u : 0u;
    const unsigned tact[7] = { 1u, tc, 0u, 0u, 1u ^ tc, tc, 1u ^ tc };
    unsigned i;

    for (i = 0; i < 7; i++)
        d[pos[i]] = (uint8_t) ((d[pos[i]] & 1u) | (tact[i] << 1));
}

void dmr_dibits_to_bits(const uint8_t *d, size_t ndibits, uint8_t *bits)
{
    size_t i;

    for (i = 0; i < ndibits; i++) {
        bits[2 * i] = (uint8_t) ((d[i] >> 1) & 1u);
        bits[2 * i + 1] = (uint8_t) (d[i] & 1u);
    }
}

void dmr_bits_to_dibits(const uint8_t *bits, size_t ndibits, uint8_t *d)
{
    size_t i;

    for (i = 0; i < ndibits; i++)
        d[i] = (uint8_t) (((bits[2 * i] & 1u) << 1) | (bits[2 * i + 1] & 1u));
}

static uint32_t get_bits(const uint8_t *b, unsigned at, unsigned n)
{
    uint32_t v = 0;
    unsigned i;

    for (i = 0; i < n; i++)
        v = (v << 1) | (b[at + i] & 1u);
    return v;
}

static void put_bits(uint8_t *b, unsigned at, unsigned n, uint32_t v)
{
    unsigned i;

    for (i = 0; i < n; i++)
        b[at + i] = (uint8_t) ((v >> (n - 1 - i)) & 1u);
}

/*
 * Golay(20,8,7) of the slot type. The code is linear: the parity of
 * a byte is the XOR of the parities of its bits.
 */
static const uint16_t golay2087_basis[8] = {
    0xB08E, 0xE093, 0x70A9, 0x60DC, 0x7036, 0xD06C, 0x90D9, 0xA03D
};

static uint32_t golay2087_word(uint8_t v)
{
    uint16_t ck = 0;
    int i;

    for (i = 0; i < 8; i++)
        if (v & (1u << i))
            ck ^= golay2087_basis[i];
    return ((uint32_t) v << 12) | ((uint32_t) (ck & 0xFFu) << 4)
           | (uint32_t) (ck >> 12);
}

int dmr_slot_type_get(const uint8_t *burst, uint8_t *cc, uint8_t *dt)
{
    uint32_t rx = (get_bits(burst, 98, 10) << 10) | get_bits(burst, 156, 10);
    int best = -1;
    int best_err = 4;
    unsigned v;

    for (v = 0; v < 256; v++) {
        int e = popcount32(rx ^ golay2087_word((uint8_t) v));

        if (e < best_err) {
            best_err = e;
            best = (int) v;
        }
    }
    if (best < 0)
        return -1;
    *cc = (uint8_t) (best >> 4);
    *dt = (uint8_t) (best & 15);
    return best_err;
}

void dmr_slot_type_put(uint8_t *burst, uint8_t cc, uint8_t dt)
{
    uint32_t w = golay2087_word((uint8_t) (((cc & 15u) << 4) | (dt & 15u)));

    put_bits(burst, 98, 10, w >> 10);
    put_bits(burst, 156, 10, w & 0x3FFu);
}

/* QR(16,7,6) of the EMB, systematic: the top seven bits are the data. */
static const uint16_t qr1676_basis[7] = {
    0x0273, 0x04E5, 0x09C9, 0x11E2, 0x21B7, 0x411E, 0x804F
};

static uint16_t qr1676_word(uint8_t v)
{
    uint16_t w = 0;
    int i;

    for (i = 0; i < 7; i++)
        if (v & (1u << i))
            w ^= qr1676_basis[i];
    return w;
}

int dmr_emb_get(const uint8_t *burst, uint8_t *cc, uint8_t *pi,
                uint8_t *lcss)
{
    uint32_t rx = (get_bits(burst, 108, 8) << 8) | get_bits(burst, 148, 8);
    int best = -1;
    int best_err = 3;
    unsigned v;

    for (v = 0; v < 128; v++) {
        int e = popcount32(rx ^ qr1676_word((uint8_t) v));

        if (e < best_err) {
            best_err = e;
            best = (int) v;
        }
    }
    if (best < 0)
        return -1;
    *cc = (uint8_t) (best >> 3);
    *pi = (uint8_t) ((best >> 2) & 1);
    *lcss = (uint8_t) (best & 3);
    return best_err;
}

void dmr_emb_put(uint8_t *burst, uint8_t cc, uint8_t pi, uint8_t lcss)
{
    uint16_t w = qr1676_word((uint8_t) (((cc & 15u) << 3) | ((pi & 1u) << 2)
                                        | (lcss & 3u)));

    put_bits(burst, 108, 8, w >> 8);
    put_bits(burst, 148, 8, w & 0xFFu);
}

/*
 * Hamming codes, systematic: k data bits then the parity bits, parity
 * j being the XOR of the data bits in mask[j]. A syndrome that matches
 * one column is a single error and is corrected.
 */
typedef struct {
    uint8_t k;
    uint8_t p;
    uint16_t mask[5];
} hamming_code;

/* (15,11,3), (13,9,3) and (16,11,4) as MMDVMHost and ETSI use them */
static const hamming_code ham15113 = { 11, 4, {
    0x01AF, 0x035E, 0x06BC, 0x04D7, 0 } };
static const hamming_code ham1393 = { 9, 4, {
    0x0006B, 0x00D7, 0x01AF, 0x0135, 0 } };
static const hamming_code ham16114 = { 11, 5, {
    0x01AF, 0x035E, 0x06BC, 0x04D7, 0x0765 } };

static unsigned hamming_syndrome(const hamming_code *h, const uint8_t *d,
                                 unsigned step)
{
    unsigned s = 0;
    unsigned j;
    unsigned i;

    for (j = 0; j < h->p; j++) {
        unsigned par = d[(h->k + j) * step] & 1u;

        for (i = 0; i < h->k; i++)
            if (h->mask[j] & (1u << i))
                par ^= d[i * step] & 1u;
        if (par)
            s |= 1u << j;
    }
    return s;
}

/* Returns 0 clean, 1 corrected, -1 uncorrectable. */
static int hamming_fix(const hamming_code *h, uint8_t *d, unsigned step)
{
    unsigned s = hamming_syndrome(h, d, step);
    unsigned i;
    unsigned j;

    if (s == 0)
        return 0;
    for (j = 0; j < h->p; j++) {
        if (s == (1u << j)) {
            d[(h->k + j) * step] ^= 1u;
            return 1;
        }
    }
    for (i = 0; i < h->k; i++) {
        unsigned col = 0;

        for (j = 0; j < h->p; j++)
            if (h->mask[j] & (1u << i))
                col |= 1u << j;
        if (col == s) {
            d[i * step] ^= 1u;
            return 1;
        }
    }
    return -1;
}

static void hamming_encode(const hamming_code *h, uint8_t *d, unsigned step)
{
    unsigned j;
    unsigned i;

    for (j = 0; j < h->p; j++) {
        unsigned par = 0;

        for (i = 0; i < h->k; i++)
            if (h->mask[j] & (1u << i))
                par ^= d[i * step] & 1u;
        d[(h->k + j) * step] = (uint8_t) par;
    }
}

/*
 * BPTC(196,96): 13 rows of 15 bits after one reserved bit. Rows 0..8
 * are Hamming(15,11), columns Hamming(13,9). The 196 bits are the 98
 * on each side of the slot type, interleaved by 181 modulo 196.
 */
static const uint8_t bptc_runs[9][2] = {
    { 4, 8 }, { 16, 11 }, { 31, 11 }, { 46, 11 }, { 61, 11 },
    { 76, 11 }, { 91, 11 }, { 106, 11 }, { 121, 11 }
};

static unsigned burst_info_index(unsigned i)
{
    return (i < 98) ? i : i + 68;
}

int dmr_bptc_get(const uint8_t *burst, uint8_t out[12])
{
    uint8_t m[196];
    unsigned a;
    unsigned r;
    unsigned c;
    unsigned pass;
    unsigned n = 0;
    int bad = 0;

    for (a = 0; a < 196; a++)
        m[a] = burst[burst_info_index((a * 181u) % 196u)] & 1u;

    for (pass = 0; pass < 5; pass++) {
        int fixed = 0;

        bad = 0;
        for (c = 0; c < 15; c++) {
            int f = hamming_fix(&ham1393, m + 1 + c, 15);

            if (f > 0)
                fixed = 1;
            else if (f < 0)
                bad = 1;
        }
        for (r = 0; r < 9; r++) {
            int f = hamming_fix(&ham15113, m + 1 + 15 * r, 1);

            if (f > 0)
                fixed = 1;
            else if (f < 0)
                bad = 1;
        }
        if (!fixed)
            break;
    }

    memset(out, 0, 12);
    for (r = 0; r < 9; r++) {
        for (c = 0; c < bptc_runs[r][1]; c++, n++)
            if (m[bptc_runs[r][0] + c])
                out[n >> 3] |= (uint8_t) (0x80u >> (n & 7));
    }
    if (bad)
        return -1;
    for (c = 0; c < 15; c++)
        if (hamming_syndrome(&ham1393, m + 1 + c, 15) != 0)
            return -1;
    return 0;
}

void dmr_bptc_put(uint8_t *burst, const uint8_t in[12])
{
    uint8_t m[196];
    unsigned a;
    unsigned r;
    unsigned c;
    unsigned n = 0;

    memset(m, 0, sizeof(m));
    for (r = 0; r < 9; r++) {
        for (c = 0; c < bptc_runs[r][1]; c++, n++)
            m[bptc_runs[r][0] + c] =
                (uint8_t) ((in[n >> 3] >> (7 - (n & 7))) & 1u);
    }
    for (r = 0; r < 9; r++)
        hamming_encode(&ham15113, m + 1 + 15 * r, 1);
    for (c = 0; c < 15; c++)
        hamming_encode(&ham1393, m + 1 + c, 15);
    for (a = 0; a < 196; a++)
        burst[burst_info_index((a * 181u) % 196u)] = m[a];
}

/* GF(256), polynomial 0x11D */
static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t p = 0;

    while (b != 0) {
        if (b & 1u)
            p ^= a;
        a = (uint8_t) ((a & 0x80u) ? (((unsigned) a << 1) ^ 0x1Du)
                                   : ((unsigned) a << 1));
        b >>= 1;
    }
    return p;
}

static void rs129_parity(const uint8_t msg[9], uint8_t par[3])
{
    static const uint8_t poly[3] = { 64, 56, 14 };
    unsigned i;

    par[0] = par[1] = par[2] = 0;
    for (i = 0; i < 9; i++) {
        uint8_t fb = (uint8_t) (msg[i] ^ par[2]);

        par[2] = (uint8_t) (par[1] ^ gf_mul(poly[2], fb));
        par[1] = (uint8_t) (par[0] ^ gf_mul(poly[1], fb));
        par[0] = gf_mul(poly[0], fb);
    }
}

static void lc_unpack(const uint8_t b[9], dmr_lc *lc)
{
    lc->flco = (uint8_t) (b[0] & 0x3Fu);
    lc->fid = b[1];
    lc->options = b[2];
    lc->dst = ((uint32_t) b[3] << 16) | ((uint32_t) b[4] << 8) | b[5];
    lc->src = ((uint32_t) b[6] << 16) | ((uint32_t) b[7] << 8) | b[8];
}

static void lc_pack(const dmr_lc *lc, uint8_t b[9])
{
    b[0] = (uint8_t) (lc->flco & 0x3Fu);
    b[1] = lc->fid;
    b[2] = lc->options;
    b[3] = (uint8_t) (lc->dst >> 16);
    b[4] = (uint8_t) (lc->dst >> 8);
    b[5] = (uint8_t) lc->dst;
    b[6] = (uint8_t) (lc->src >> 16);
    b[7] = (uint8_t) (lc->src >> 8);
    b[8] = (uint8_t) lc->src;
}

int dmr_full_lc_get(const uint8_t in[12], uint8_t mask, dmr_lc *lc)
{
    uint8_t par[3];

    rs129_parity(in, par);
    if ((uint8_t) (in[9] ^ mask) != par[2] ||
        (uint8_t) (in[10] ^ mask) != par[1] ||
        (uint8_t) (in[11] ^ mask) != par[0])
        return -1;
    lc_unpack(in, lc);
    return 0;
}

void dmr_full_lc_put(const dmr_lc *lc, uint8_t mask, uint8_t out[12])
{
    uint8_t par[3];

    lc_pack(lc, out);
    rs129_parity(out, par);
    out[9] = (uint8_t) (par[2] ^ mask);
    out[10] = (uint8_t) (par[1] ^ mask);
    out[11] = (uint8_t) (par[0] ^ mask);
}

/*
 * Embedded LC: 72 bits of LC and a five-bit checksum in a 8 x 16
 * matrix, rows 0..6 Hamming(16,11,4), row 7 column parity, sent
 * column by column.
 */
static const uint8_t emb_runs[7][2] = {
    { 0, 11 }, { 16, 11 }, { 32, 10 }, { 48, 10 }, { 64, 10 },
    { 80, 10 }, { 96, 10 }
};
static const uint8_t emb_crc_at[5] = { 42, 58, 74, 90, 106 };

static unsigned emb_cs5(const uint8_t b[9])
{
    unsigned s = 0;
    unsigned i;

    for (i = 0; i < 9; i++)
        s += b[i];
    return s % 31u;
}

int dmr_emb_lc_add(dmr_emb_lc *e, const uint8_t *burst, uint8_t lcss,
                   dmr_lc *lc)
{
    uint8_t m[128];
    uint8_t b[9];
    unsigned a;
    unsigned r;
    unsigned c;
    unsigned n = 0;
    unsigned cs = 0;

    if (lcss == 1) {
        memcpy(e->raw, burst + 116, 32);
        e->state = 1;
        return 0;
    }
    if (lcss == 3 && (e->state == 1 || e->state == 2)) {
        memcpy(e->raw + 32 * e->state, burst + 116, 32);
        e->state++;
        return 0;
    }
    if (lcss != 2 || e->state != 3) {
        e->state = 0;
        return 0;
    }
    memcpy(e->raw + 96, burst + 116, 32);
    e->state = 0;

    for (a = 0, r = 0; a < 128; a++) {
        m[r] = e->raw[a] & 1u;
        r += 16;
        if (r > 127)
            r -= 127;
    }
    for (r = 0; r < 7; r++)
        if (hamming_fix(&ham16114, m + 16 * r, 1) < 0)
            return 0;
    /*
     * Row 7 has no code of its own: one wrong bit there fails a single
     * column. The rows and the checksum still guard the data.
     */
    for (c = 0, n = 0; c < 16; c++) {
        unsigned p = 0;

        for (r = 0; r < 8; r++)
            p ^= m[16 * r + c];
        n += p;
    }
    if (n > 1)
        return 0;
    n = 0;
    memset(b, 0, sizeof(b));
    for (r = 0; r < 7; r++)
        for (c = 0; c < emb_runs[r][1]; c++, n++)
            if (m[emb_runs[r][0] + c])
                b[n >> 3] |= (uint8_t) (0x80u >> (n & 7));
    for (c = 0; c < 5; c++)
        cs = (cs << 1) | m[emb_crc_at[c]];
    if (cs != emb_cs5(b))
        return 0;
    lc_unpack(b, lc);
    return 1;
}

void dmr_emb_lc_build(const dmr_lc *lc, uint8_t frag[4][32])
{
    uint8_t m[128];
    uint8_t b[9];
    unsigned a;
    unsigned r;
    unsigned c;
    unsigned n = 0;
    unsigned cs;

    lc_pack(lc, b);
    cs = emb_cs5(b);
    memset(m, 0, sizeof(m));
    for (r = 0; r < 7; r++)
        for (c = 0; c < emb_runs[r][1]; c++, n++)
            m[emb_runs[r][0] + c] =
                (uint8_t) ((b[n >> 3] >> (7 - (n & 7))) & 1u);
    for (c = 0; c < 5; c++)
        m[emb_crc_at[c]] = (uint8_t) ((cs >> (4 - c)) & 1u);
    for (r = 0; r < 7; r++)
        hamming_encode(&ham16114, m + 16 * r, 1);
    for (c = 0; c < 16; c++) {
        unsigned p = 0;

        for (r = 0; r < 7; r++)
            p ^= m[16 * r + c];
        m[112 + c] = (uint8_t) p;
    }
    for (a = 0, r = 0; a < 128; a++) {
        frag[a >> 5][a & 31] = m[r];
        r += 16;
        if (r > 127)
            r -= 127;
    }
}

void dmr_emb_frag_put(uint8_t *burst, const uint8_t *frag32)
{
    if (frag32 == NULL)
        memset(burst + 116, 0, 32);
    else
        memcpy(burst + 116, frag32, 32);
}

/* Voice: frame 1 at 0..71, frame 2 at 72..107 + 156..191, frame 3 at 192..263 */
static unsigned voice_index(unsigned f, unsigned i)
{
    if (f == 0)
        return i;
    if (f == 1)
        return (i < 36) ? 72 + i : 156 + (i - 36);
    return 192 + i;
}

void dmr_voice_get(const uint8_t *burst, uint8_t ambe[3][9])
{
    unsigned f;
    unsigned i;

    for (f = 0; f < 3; f++) {
        memset(ambe[f], 0, 9);
        for (i = 0; i < 72; i++)
            if (burst[voice_index(f, i)] & 1u)
                ambe[f][i >> 3] |= (uint8_t) (0x80u >> (i & 7));
    }
}

void dmr_voice_put(uint8_t *burst, const uint8_t ambe[3][9])
{
    unsigned f;
    unsigned i;

    for (f = 0; f < 3; f++)
        for (i = 0; i < 72; i++)
            burst[voice_index(f, i)] =
                (uint8_t) ((ambe[f][i >> 3] >> (7 - (i & 7))) & 1u);
}
