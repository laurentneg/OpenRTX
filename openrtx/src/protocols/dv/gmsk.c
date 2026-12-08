/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/dv/gmsk.h"
#include <math.h>
#include <string.h>

#define GMSK_SPS  (GMSK_RATE / GMSK_BPS)
#define GMSK_SPAN 3
#define GMSK_TAPS (GMSK_SPAN * GMSK_SPS)
/*
 * D-STAR peak deviation is about ±1200 Hz. M17's outer symbol is
 * about 23000 counts at ±2400 Hz on this radio.
 */
#define GMSK_AMP  11500

static float taps[GMSK_TAPS];
static int taps_ready;

static void gmsk_init(void)
{
    const float bt = 0.5f;
    int mid = (GMSK_TAPS - 1) / 2;
    float sum = 0.0f;
    int i;

    if (taps_ready)
        return;

    for (i = 0; i < GMSK_TAPS; i++) {
        float t = (float) (i - mid) / (float) GMSK_SPS;
        float a = 3.14159265f * 1.6986436f * bt * t;

        taps[i] = expf(-a * a);
        sum += taps[i];
    }
    for (i = 0; i < GMSK_TAPS; i++)
        taps[i] /= sum;
    taps_ready = 1;
}

/* Bit-center delay of a held-NRZ gaussian, in samples. */
static int gmsk_delay(void)
{
    return (GMSK_TAPS - 1) / 2 + GMSK_SPS / 2;
}

size_t gmsk_samples(size_t nbits)
{
    if (nbits == 0)
        return 0;
    return nbits * GMSK_SPS + GMSK_TAPS - 1;
}

size_t gmsk_bit_center(size_t bit_index)
{
    return (size_t) gmsk_delay() + bit_index * GMSK_SPS;
}

size_t gmsk_mod(const uint8_t *bits, size_t nbits,
                int16_t *out, size_t cap)
{
    size_t ns;
    size_t i;

    gmsk_init();
    ns = gmsk_samples(nbits);
    if (bits == NULL || out == NULL || ns == 0 || cap < ns)
        return 0;

    memset(out, 0, ns * sizeof(int16_t));

    for (i = 0; i < nbits; i++) {
        float nrz = bits[i] ? 1.0f : -1.0f;
        int k;

        for (k = 0; k < GMSK_SPS; k++) {
            size_t at = i * GMSK_SPS + (size_t) k;
            int t;

            for (t = 0; t < GMSK_TAPS; t++) {
                float s = (float) out[at + (size_t) t];

                s += nrz * taps[t] * (float) GMSK_AMP;
                if (s > 32767.0f)
                    s = 32767.0f;
                if (s < -32767.0f)
                    s = -32767.0f;
                out[at + (size_t) t] = (int16_t) s;
            }
        }
    }
    return ns;
}

/*
 * Transmit. The NRZ input is held for GMSK_SPS samples, so the 30-tap
 * filter output at sample k of a bit only depends on the last four
 * bits: out = sum over j of nrz[i - j] * pulse[j][k]. The pulse table
 * is built once from the taps (already scaled by GMSK_AMP); a sample
 * then costs four integer multiply-adds instead of a 30-tap float
 * filter and a 29-float shift. Same output as before to within
 * rounding. At 48 kHz that left more CPU to the voice encoder thread.
 */
#define GMSK_HIST ((GMSK_TAPS + GMSK_SPS - 1) / GMSK_SPS + 1)
static int32_t tx_pulse[GMSK_HIST][GMSK_SPS];
static int     tx_pulse_ready;
static int8_t  tx_bits[GMSK_HIST];   /* nrz of bit i, i-1, ...: +1, -1, or 0 before the start */

static void gmsk_tx_init(void)
{
    int j;
    int k;

    gmsk_init();
    if (tx_pulse_ready)
        return;
    for (j = 0; j < GMSK_HIST; j++) {
        for (k = 0; k < GMSK_SPS; k++) {
            float acc = 0.0f;
            int t;

            /* tx_hist[t] held the sample t steps back: bit (t - k + SPS - 1) / SPS back */
            for (t = 0; t < GMSK_TAPS; t++)
                if ((t + (GMSK_SPS - 1 - k)) / GMSK_SPS == j)
                    acc += taps[t];
            tx_pulse[j][k] = (int32_t) lrintf(acc * (float) GMSK_AMP * 256.0f);
        }
    }
    tx_pulse_ready = 1;
}

void gmsk_tx_reset(void)
{
    memset(tx_bits, 0, sizeof(tx_bits));
}

size_t gmsk_tx(const uint8_t *bits, size_t nbits,
               int16_t *out, size_t cap)
{
    size_t n;
    size_t i;

    gmsk_tx_init();
    if (bits == NULL || out == NULL || nbits == 0)
        return 0;
    n = nbits * (size_t) GMSK_SPS;
    if (cap < n)
        return 0;

    for (i = 0; i < nbits; i++) {
        int k;
        int j;

        memmove(tx_bits + 1, tx_bits, GMSK_HIST - 1);
        tx_bits[0] = bits[i] ? 1 : -1;
        for (k = 0; k < GMSK_SPS; k++) {
            int32_t acc = 0;

            for (j = 0; j < GMSK_HIST; j++)
                acc += tx_bits[j] * tx_pulse[j][k];
            acc = (acc + 128) >> 8;
            if (acc > 32767)
                acc = 32767;
            if (acc < -32767)
                acc = -32767;
            out[i * (size_t) GMSK_SPS + (size_t) k] = (int16_t) acc;
        }
    }
    return n;
}

size_t gmsk_demod(const int16_t *in, size_t nsamp,
                  uint8_t *bits, size_t nbits)
{
    int delay = gmsk_delay();
    size_t i;

    if (in == NULL || bits == NULL)
        return 0;

    for (i = 0; i < nbits; i++) {
        size_t at = (size_t) delay + i * GMSK_SPS;

        if (at >= nsamp)
            return i;
        bits[i] = (in[at] >= 0) ? 1 : 0;
    }
    return nbits;
}

/* Set by gmsk_sync when the discriminator is upside down. */
static int sync_invert;

int gmsk_sync_inverted(void)
{
    return sync_invert;
}

/*
 * How many sync bits match the samples at this alignment. The index
 * is the same one gmsk_demod() slices, so a hit can be demodulated
 * without a second search. -1 when the pattern does not fit.
 */
static int gmsk_matches(const int16_t *in, size_t nsamp, size_t pos,
                        const uint8_t *bits, size_t nbits)
{
    int delay = gmsk_delay();
    int hit = 0;
    size_t i;

    for (i = 0; i < nbits; i++) {
        size_t at = pos + (size_t) delay + i * GMSK_SPS;
        int bit;

        if (at >= nsamp)
            return -1;
        bit = (in[at] >= 0) ? 1 : 0;
        if (bit == (bits[i] ? 1 : 0))
            hit++;
    }
    return hit;
}

int gmsk_sync(const int16_t *in, size_t nsamp,
              const uint8_t *bits, size_t nbits)
{
    int delay = gmsk_delay();
    size_t span;
    size_t pos;
    size_t step = 2;
    size_t from;
    size_t to;
    int best = -1;
    int best_hit = 0;
    int best_inv = 0;
    int need;

    sync_invert = 0;
    if (in == NULL || bits == NULL || nbits == 0 || nbits > 64)
        return -1;
    span = (size_t) delay + (nbits - 1) * GMSK_SPS;
    if (nsamp <= span)
        return -1;

    /*
     * Three quarters of the bits. A random slice lands near half, so
     * this still rejects noise, and a real header survives the
     * discriminator's filtering. Both polarities are scored: the C62
     * path can come out upside down relative to the bit table.
     */
    need = (int) ((nbits * 3) / 4);
    if (need < 1)
        need = 1;

    for (pos = 0; pos + span < nsamp; pos += step) {
        int hit = gmsk_matches(in, nsamp, pos, bits, nbits);
        int inv;

        if (hit < 0)
            continue;
        inv = (int) nbits - hit;
        if (hit > best_hit) {
            best_hit = hit;
            best = (int) pos;
            best_inv = 0;
        }
        if (inv > best_hit) {
            best_hit = inv;
            best = (int) pos;
            best_inv = 1;
        }
    }

    if (best >= 0) {
        from = ((size_t) best > step) ? (size_t) best - step : 0;
        to = (size_t) best + step;
        if (to + span >= nsamp)
            to = nsamp - span - 1;
        for (pos = from; pos <= to; pos++) {
            int hit = gmsk_matches(in, nsamp, pos, bits, nbits);
            int inv;

            if (hit < 0)
                continue;
            inv = (int) nbits - hit;
            if (hit > best_hit) {
                best_hit = hit;
                best = (int) pos;
                best_inv = 0;
            }
            if (inv > best_hit) {
                best_hit = inv;
                best = (int) pos;
                best_inv = 1;
            }
        }
    }

    if (best < 0 || best_hit < need)
        return -1;
    sync_invert = best_inv;
    return best;
}
