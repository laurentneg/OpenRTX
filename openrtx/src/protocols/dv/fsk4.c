/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/dv/fsk4.h"

/* Default +1 level. Callers set the real deviation with fsk4_set_unit. */
static int fsk4_unit = 6000;

void fsk4_set_unit(int counts)
{
    if (counts < 200)
        counts = 200;
    if (counts > 12000)
        counts = 12000;
    fsk4_unit = counts;
}

/* Last symbol, so a frame continues the previous edge. */
static int16_t tx_prev;

static int symbol_level(uint8_t dibit)
{
    static const int lvl[4] = { 1, 3, -1, -3 };

    return lvl[dibit & 3];
}

void fsk4_tx_reset(void)
{
    tx_prev = 0;
}

static uint8_t level_to_dibit(int avg, int unit)
{
    unsigned best = 0;
    int best_d = 0x7fffffff;
    unsigned i;

    if (unit < 1)
        unit = 1;

    for (i = 0; i < 4; i++) {
        int d = avg - symbol_level((uint8_t) i) * unit;

        if (d < 0)
            d = -d;
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    return (uint8_t) best;
}

/* Middle of the symbol, where an RRC eye is open. */
static int symbol_eye(const int16_t *in, int sps, size_t sym)
{
    int from = sps / 2 - sps / 8;
    int to = sps / 2 + sps / 8;
    int32_t acc = 0;
    int n;
    int t;

    if (from < 0)
        from = 0;
    if (to > sps)
        to = sps;
    if (to <= from)
        to = from + 1;
    n = to - from;
    for (t = from; t < to; t++)
        acc += in[sym * (size_t) sps + (size_t) t];
    return (int) (acc / n);
}

int fsk4_sps(int sym_rate)
{
    if (sym_rate <= 0 || (FSK4_RATE % sym_rate) != 0)
        return 0;
    return FSK4_RATE / sym_rate;
}

size_t fsk4_mod(const uint8_t *dibits, size_t n, int sym_rate,
                int16_t *out, size_t cap)
{
    int sps = fsk4_sps(sym_rate);
    size_t i;

    if (sps == 0 || out == NULL || dibits == NULL)
        return 0;
    if (cap < n * (size_t) sps)
        return 0;

    for (i = 0; i < n; i++) {
        int16_t level = (int16_t) (symbol_level(dibits[i]) * fsk4_unit);
        int edge = sps / 5;
        int k;

        if (edge < 1)
            edge = 1;
        for (k = 0; k < sps; k++) {
            int16_t s = level;

            /* Ramp only the leading edge. The eye stays at full level. */
            if (k < edge)
                s = (int16_t) (tx_prev
                    + (int32_t) (level - tx_prev) * (k + 1) / edge);
            out[i * (size_t) sps + (size_t) k] = s;
        }
        tx_prev = level;
    }
    return n * (size_t) sps;
}

size_t fsk4_demod(const int16_t *in, size_t n, int sym_rate,
                  uint8_t *dibits, size_t cap)
{
    int sps = fsk4_sps(sym_rate);
    size_t count;
    size_t i;

    if (sps == 0 || in == NULL || dibits == NULL)
        return 0;

    count = n / (size_t) sps;
    if (count > cap)
        count = cap;

    /*
     * The symbol centres follow the loudest sample. A fixed full-scale
     * table slices a real discriminator signal into the inner levels.
     */
    {
        int peak = 1;
        int unit;
        size_t s;

        for (s = 0; s < count * (size_t) sps; s++) {
            int v = in[s];

            if (v < 0)
                v = -v;
            if (v > peak)
                peak = v;
        }
        unit = peak / 3;

        for (i = 0; i < count; i++)
            dibits[i] = level_to_dibit(symbol_eye(in, sps, i), unit);
    }
    return count;
}

static int32_t fsk4_score(const int16_t *in, int sps,
                          const uint8_t *sync, size_t ns)
{
    int32_t score = 0;
    size_t k;

    for (k = 0; k < ns; k++)
        score += symbol_eye(in, sps, k) * symbol_level(sync[k]);
    return score;
}

/* Set by fsk4_sync when the discriminator is upside down. */
static int sync_invert;

int fsk4_sync_inverted(void)
{
    return sync_invert;
}

/*
 * Correlation about 0.29, either polarity. Checked once, at the
 * winning offset: a test on every step does not keep up with 48 kHz.
 */
static int fsk4_shaped(const int16_t *in, int sps,
                       const uint8_t *sync, size_t ns)
{
    int64_t dot = 0;
    int64_t sig = 0;
    int64_t ref = 0;
    uint64_t mag;
    size_t k;

    for (k = 0; k < ns; k++) {
        int acc = symbol_eye(in, sps, k);
        int ideal = symbol_level(sync[k]);

        dot += (int64_t) acc * ideal;
        sig += (int64_t) acc * acc;
        ref += (int64_t) ideal * ideal;
    }
    if (sig <= 0 || ref <= 0)
        return 0;
    mag = (uint64_t) ((dot < 0) ? -dot : dot);
    return mag * mag > ((uint64_t) sig * (uint64_t) ref) / 12u;
}

int fsk4_sync(const int16_t *in, size_t n, int sym_rate,
              const uint8_t *sync, size_t ns)
{
    int sps = fsk4_sps(sym_rate);
    size_t need;
    size_t pos;
    int best = -1;
    int32_t best_mag = 0;
    int inverted = 0;

    sync_invert = 0;
    if (sps == 0 || in == NULL || sync == NULL || ns == 0)
        return -1;

    need = ns * (size_t) sps;
    if (n < need)
        return -1;

    /*
     * Same reason as gmsk_sync: a one-sample scan of a long capture
     * stalls the RTX thread. Step, then check the neighbours. The
     * larger magnitude wins, so an inverted discriminator still locks.
     */
    for (pos = 0; pos + need <= n; pos += 1) {
        int32_t score = fsk4_score(in + pos, sps, sync, ns);
        int32_t mag = (score < 0) ? -score : score;

        if (mag > best_mag) {
            best_mag = mag;
            best = (int) pos;
            inverted = score < 0;
        }
    }

    if (best >= 0) {
        size_t from = ((size_t) best > 4) ? (size_t) best - 4 : 0;
        size_t to = (size_t) best + 4;

        if (to + need > n)
            to = n - need;
        for (pos = from; pos <= to; pos++) {
            int32_t score = fsk4_score(in + pos, sps, sync, ns);
            int32_t mag = (score < 0) ? -score : score;

            if (mag > best_mag) {
                best_mag = mag;
                best = (int) pos;
                inverted = score < 0;
            }
        }
    }

    if (best < 0 || !fsk4_shaped(in + best, sps, sync, ns))
        return -1;
    sync_invert = inverted;
    return best;
}
