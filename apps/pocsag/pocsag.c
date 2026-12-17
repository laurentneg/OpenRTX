/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * POCSAG receiver (pocsag.h). Per sample: a slicer level that follows the
 * carrier offset, a bit clock locked on the transitions, the bit summed
 * over its period. Hunting, the last 64 bits are compared with the end
 * of the preamble and the sync codeword; once in step, codewords are read
 * 16 to a batch and the next sync is checked.
 */

#include "pocsag.h"
#include <string.h>

#define BCH_POLY 0x769u /* x^10+x^9+x^8+x^6+x^5+x^3+1 */
#define PREAMBLE 0xAAAAAAAAu

/* Slicer level time constants (samples, as shifts). */
#define MID_HUNT 9
#define MID_SYNCED 12
/* Clock correction on a transition (shift of the phase error). */
#define PLL_HUNT 3
#define PLL_SYNCED 5
/* Errors allowed in the sync codeword: hunting after a preamble, without
 * one (late entry), and between batches. */
#define SYNC_ERR_PRE 2
#define SYNC_ERR_BARE 0
#define SYNC_ERR_BATCH 4
#define PRE_ERR 3
#define MISSES_MAX 1

static const char numeric[16] = { '0', '1', '2', '3', '4', '5', '6', '7',
                                  '8', '9', '*', 'U', ' ', '-', ')', '(' };

static uint16_t syn_bit[31]; /* syndrome of each of the 31 BCH bits */
static bool syn_ready;

static unsigned popcount32(uint32_t v)
{
    unsigned n = 0;

    while (v) {
        v &= v - 1u;
        n++;
    }
    return n;
}

/* Remainder of a 31-bit word (bit 30 first) by the BCH generator. */
static uint16_t bch_rem(uint32_t w31)
{
    for (int b = 30; b >= 10; b--)
        if (w31 & (1u << b))
            w31 ^= BCH_POLY << (b - 10);
    return (uint16_t)(w31 & 0x3FFu);
}

static void syn_init(void)
{
    if (syn_ready)
        return;
    for (int i = 0; i < 31; i++)
        syn_bit[i] = bch_rem(1u << i);
    syn_ready = true;
}

uint32_t pocsag_encode(uint32_t data21)
{
    uint32_t w31 = (data21 & 0x1FFFFFu) << 10;
    uint32_t cw;

    w31 |= bch_rem(w31);
    cw = w31 << 1;
    return cw | (popcount32(cw) & 1u);
}

int pocsag_correct(uint32_t *cw)
{
    uint32_t w = *cw;
    uint16_t s;
    int fixed = 0;

    syn_init();
    s = bch_rem(w >> 1);
    if (s != 0) {
        int i, j;

        for (i = 0; i < 31; i++)
            if (syn_bit[i] == s)
                break;
        if (i < 31) {
            w ^= 1u << (i + 1);
            fixed = 1;
        } else {
            for (i = 0; i < 31; i++) {
                for (j = i + 1; j < 31; j++)
                    if ((uint16_t)(syn_bit[i] ^ syn_bit[j]) == s)
                        break;
                if (j < 31)
                    break;
            }
            if (i == 31)
                return -1;
            w ^= (1u << (i + 1)) | (1u << (j + 1));
            fixed = 2;
        }
    }
    if (popcount32(w) & 1u) {
        /* The parity bit itself, after at most one other error. */
        if (fixed == 2)
            return -1;
        w ^= 1u;
        fixed++;
    }
    *cw = w;
    return fixed;
}

void pocsag_init(pocsag_rx_t *rx, uint16_t baud, uint32_t fs, pocsag_cb_t cb,
                 void *ctx)
{
    uint8_t mode = rx->text_mode;

    syn_init();
    memset(rx, 0, sizeof(*rx));
    rx->baud = baud;
    rx->fs = fs;
    rx->inc = (uint32_t)(((uint64_t)baud << 32) / fs);
    rx->box_len = (uint8_t)(fs / (2u * baud));
    if (rx->box_len < 1)
        rx->box_len = 1;
    if (rx->box_len > sizeof(rx->box) / sizeof(rx->box[0]))
        rx->box_len = sizeof(rx->box) / sizeof(rx->box[0]);
    rx->cb = cb;
    rx->ctx = ctx;
    rx->text_mode = mode;
}

/* ------------------------------------------------------------ messages */

static int bit_at(const uint8_t *bits, unsigned i)
{
    return (bits[i >> 3] >> (7 - (i & 7))) & 1;
}

/* Message bit i comes from a codeword that could not be corrected. */
static bool bad_at(const uint8_t *bad, unsigned i)
{
    unsigned cw = i / 20u;

    return bad != NULL && ((bad[cw >> 3] >> (cw & 7)) & 1);
}

void pocsag_text(const uint8_t *bits, const uint8_t *bad, unsigned nbits,
                 bool alpha, char *out)
{
    unsigned n = 0;

    if (alpha) {
        for (unsigned i = 0; i + 7 <= nbits && n < POCSAG_TEXT_MAX; i += 7) {
            unsigned c = 0;

            for (unsigned k = 0; k < 7; k++)
                c |= (unsigned)bit_at(bits, i + k) << k;
            if (bad_at(bad, i) || bad_at(bad, i + 6)) {
                out[n++] = '?'; /* a damaged character, not the end */
                continue;
            }
            if (c == 0 || c == 0x03 || c == 0x04 || c == 0x17)
                break; /* NUL, ETX, EOT, ETB: end of the text */
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
            if (c < 32 || c > 126)
                continue;
            out[n++] = (char)c;
        }
    } else {
        for (unsigned i = 0; i + 4 <= nbits && n < POCSAG_TEXT_MAX; i += 4) {
            unsigned d = 0;

            for (unsigned k = 0; k < 4; k++)
                d |= (unsigned)bit_at(bits, i + k) << k;
            out[n++] = bad_at(bad, i) ? '?' : numeric[d];
        }
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = '\0';
}

static void emit(pocsag_rx_t *rx)
{
    pocsag_msg_t m;

    if (!rx->in_msg)
        return;
    rx->in_msg = false;

    memset(&m, 0, sizeof(m));
    m.ric = rx->ric;
    m.func = rx->func;
    m.baud = rx->baud;
    m.fixed = rx->fixed;
    if (rx->text_mode == POCSAG_TEXT_NUMERIC)
        m.alpha = false;
    else if (rx->text_mode == POCSAG_TEXT_ALPHA)
        m.alpha = true;
    else
        m.alpha = rx->func != 0;
    m.nbits = rx->nmbits;
    memcpy(m.bits, rx->mbits, sizeof(m.bits));
    memcpy(m.bad, rx->mbad, sizeof(m.bad));
    pocsag_text(m.bits, m.bad, m.nbits, m.alpha, m.text);

    if (rx->cb != NULL)
        rx->cb(&m, rx->ctx);
}

/* The 20 message bits of a codeword, at the end of the message. */
static void add_bits(pocsag_rx_t *rx, uint32_t cw, bool bad)
{
    unsigned k = rx->nmbits / 20u;

    if (rx->nmbits + 20u > POCSAG_BITS_MAX)
        return;
    if (bad)
        rx->mbad[k >> 3] |= (uint8_t)(1u << (k & 7));
    for (int b = 30; b >= 11; b--) {
        if (cw & (1u << b))
            rx->mbits[rx->nmbits >> 3] |= (uint8_t)(0x80u >> (rx->nmbits & 7));
        rx->nmbits++;
    }
}

static void codeword(pocsag_rx_t *rx, uint32_t cw, uint8_t index)
{
    int fixed;

    if (cw == POCSAG_IDLE) {
        emit(rx);
        return;
    }
    fixed = pocsag_correct(&cw);
    if (fixed < 0) {
        rx->errors++;
        /*
         * One damaged word inside a message: its characters show as '?'
         * and the message goes on. Two in a row end it (signal lost).
         */
        if (!rx->in_msg)
            return;
        /* A message starts with a good word, else nothing is kept. */
        if (rx->nmbits == 0 || ++rx->bad_run >= 2) {
            emit(rx);
            return;
        }
        add_bits(rx, cw | 0x80000000u, true);
        return;
    }
    rx->bad_run = 0;
    if (cw == POCSAG_IDLE) {
        emit(rx);
        return;
    }
    if ((cw & 0x80000000u) == 0) {
        /* Address: 18 bits, the frame gives the 3 low ones. */
        emit(rx);
        rx->in_msg = true;
        rx->ric = (((cw >> 13) & 0x3FFFFu) << 3) | (uint32_t)(index >> 1);
        rx->func = (uint8_t)((cw >> 11) & 3u);
        rx->fixed = (uint8_t)fixed;
        rx->nmbits = 0;
        rx->bad_run = 0;
        memset(rx->mbits, 0, sizeof(rx->mbits));
        memset(rx->mbad, 0, sizeof(rx->mbad));
        return;
    }
    if (!rx->in_msg)
        return;
    rx->fixed = (uint8_t)(rx->fixed + fixed);
    add_bits(rx, cw, false);
}

/* ------------------------------------------------------------ bits */

static void lose(pocsag_rx_t *rx)
{
    emit(rx);
    rx->synced = false;
    rx->misses = 0;
}

static void bit_in(pocsag_rx_t *rx, int bit)
{
    rx->hist = (rx->hist << 1) | (rx->sr >> 31);
    rx->sr = (rx->sr << 1) | (uint32_t)(bit & 1);

    if (!rx->synced) {
        unsigned e = popcount32(rx->sr ^ POCSAG_SYNC);
        unsigned ei = popcount32(rx->sr ^ ~POCSAG_SYNC);
        bool inv = ei < e;
        unsigned err = inv ? ei : e;
        uint32_t pre = inv ? ~rx->hist : rx->hist;
        bool preamble = popcount32(pre ^ PREAMBLE) <= PRE_ERR
                     || popcount32(pre ^ ~PREAMBLE) <= PRE_ERR;

        if (err <= SYNC_ERR_BARE || (preamble && err <= SYNC_ERR_PRE)) {
            rx->synced = true;
            rx->inverted = inv;
            rx->nbits = 0;
            rx->ncw = 0;
            rx->misses = 0;
            rx->syncs++;
        }
        return;
    }

    if (++rx->nbits < 32)
        return;
    rx->nbits = 0;
    {
        uint32_t w = rx->inverted ? ~rx->sr : rx->sr;

        if (rx->ncw < 16) {
            codeword(rx, w, rx->ncw);
            rx->ncw++;
            return;
        }
        /* After 16 codewords: the next batch's sync. */
        rx->ncw = 0;
        if (popcount32(w ^ POCSAG_SYNC) <= SYNC_ERR_BATCH) {
            rx->misses = 0;
            rx->syncs++;
        } else if (++rx->misses > MISSES_MAX) {
            lose(rx);
        }
    }
}

void pocsag_push(pocsag_rx_t *rx, int16_t x)
{
    int32_t v;
    uint32_t old = rx->phase;

    /* Half a bit of moving average: the noise out, the edges kept. */
    rx->box_sum += x - rx->box[rx->box_pos];
    rx->box[rx->box_pos] = x;
    if (++rx->box_pos >= rx->box_len)
        rx->box_pos = 0;
    x = (int16_t)(rx->box_sum / rx->box_len);

    v = ((int32_t)x << 8) - rx->mid;
    rx->mid += v >> (rx->synced ? MID_SYNCED : MID_HUNT);

    /* A transition belongs at the bit boundary, phase 0. */
    if ((v < 0) != (rx->prev < 0)) {
        int32_t e = (int32_t)rx->phase;

        rx->phase -= (uint32_t)(e >> (rx->synced ? PLL_SYNCED : PLL_HUNT));
        old = rx->phase;
    }
    rx->prev = v;

    rx->acc += v >> 8;
    rx->phase += rx->inc;
    if (rx->phase < old) {
        /* End of a bit: 1 is the lower frequency (negative). */
        bit_in(rx, rx->acc < 0);
        rx->acc = 0;
    }
}
