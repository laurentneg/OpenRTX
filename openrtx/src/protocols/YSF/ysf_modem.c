/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * YSF C4FM modem: mirror of the NXDN 8 kHz modem at 4800 symbols/s.
 */
#include "protocols/YSF/ysf_modem.h"
#include <string.h>
#include "ysf_modem_tables.inc"
#include "c4fm_tx_pulses.inc"

enum { SPAN = (YSF_TX_TAPS - 1) / 2 };
_Static_assert(sizeof(p25_tx_pulse[0]) == sizeof(ysf_tx_pulse[0]) &&
               sizeof(dmr_tx_pulse[0]) == sizeof(ysf_tx_pulse[0]),
               "transmit pulses of YSF_TX_TAPS taps");

void ysf_hpf_inverse_init(ysf_hpf_inverse *h, uint16_t corner_hz, uint8_t leak_shift)
{
    memset(h, 0, sizeof *h);
    h->leak_shift = leak_shift;
    if (!corner_hz) return;
    /* 1/a = 1 + 2 pi fc / fs, Q15: 2 pi / 8000 = 0.000785398 = 25.736 / 32768 */
    h->inv_a_q15 = 32768 + (int32_t)((uint32_t)corner_hz * 25736u / 1000u);
}

int16_t ysf_hpf_inverse_step(ysf_hpf_inverse *h, int16_t y)
{
    if (!h->inv_a_q15) return y;
    int32_t gain = (int32_t)(((int64_t)y * h->inv_a_q15) >> 15);
    /* state in Q4 */
    h->x_q4 = h->x_q4 - (h->x_q4 >> h->leak_shift) + ((gain - h->y_prev) * 16);
    h->y_prev = y;
    int32_t x = h->x_q4 >> 4;
    return (int16_t)(x > 32767 ? 32767 : x < -32767 ? -32767 : x);
}

void ysf_deemph_inverse_init(ysf_deemph_inverse *e, uint16_t tau_us)
{
    memset(e, 0, sizeof *e);
    if (!tau_us) return;
    /* 2 tau fs = 16 tau_us / 1000: a = (16 tau - 1000) / (16 tau + 1000), 1 / (1 - a) = (16 tau + 1000) / 2000 */
    int32_t k = 16 * (int32_t)tau_us;
    if (k <= 1000) return;          /* a corner above 2.5 kHz: nothing to undo in the symbol band */
    e->a_q15 = (int32_t)(((int64_t)(k - 1000) << 15) / (k + 1000));
    e->inv_q12 = (int32_t)(((int64_t)(k + 1000) << 12) / 2000);
}

int16_t ysf_deemph_inverse_step(ysf_deemph_inverse *e, int16_t y)
{
    if (!e->a_q15) return y;
    int32_t d = (int32_t)y - (int32_t)(((int64_t)e->prev * e->a_q15) >> 15);
    e->prev = y;
    int32_t x = (int32_t)(((int64_t)d * e->inv_q12) >> 12);
    return (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}

static const int8_t level[4] = { 1, 3, -1, -3 };   /* dibit 00 +1, 01 +3, 10 -1, 11 -3 */

void ysf_mod_init(ysf_mod *m, int32_t gain_q8)
{
    memset(m, 0, sizeof *m);
    m->gain_q8 = gain_q8;
}

void ysf_mod_set_pulse(ysf_mod *m, uint8_t pulse)
{
    m->pulse = (pulse <= YSF_PULSE_DMR) ? pulse : YSF_PULSE_C4FM;
}

static const int16_t *pulse_row(const ysf_mod *m, unsigned phase)
{
    if (m->pulse == YSF_PULSE_P25) return p25_tx_pulse[phase];
    if (m->pulse == YSF_PULSE_DMR) return dmr_tx_pulse[phase];
    return ysf_tx_pulse[phase];
}

static size_t emit(ysf_mod *m, int16_t *out)
{
    /* Symbol k = symbols - 1 just arrived: sample n is complete when floor(0.6 n) + SPAN <= k */
    size_t w = 0;
    int32_t k = (int32_t)m->symbols - 1;
    for (;;) {
        uint32_t n = m->samples;
        int32_t base = (int32_t)(n * 3u / 5u);
        if (base + SPAN > k) break;
        const int16_t *tab = pulse_row(m, n % 5u);
        int32_t acc = 0;
        for (int j = -SPAN; j <= SPAN; j++) {
            int32_t idx = base - j;
            if (idx < 0) continue;
            acc += (int32_t)m->sym[idx & 15] * tab[j + SPAN];
        }
        /* acc: levels (units of 900 Hz) x Q14; out = acc * 900 Hz * gain / 2^14 / 2^8 */
        int64_t v = (int64_t)acc * YSF_INNER_HZ * m->gain_q8 >> 22;
        /* Symmetric limit: the C62 transmit path negates the samples,
         * and -(-32768) wraps to -32768, a full-scale spike of the
         * wrong sign. */
        out[w++] = ysf_hpf_inverse_step(&m->pre, (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v));
        m->samples++;
    }
    return w;
}

size_t ysf_mod_dibit(ysf_mod *m, uint8_t dibit, int16_t out[4])
{
    m->sym[m->symbols & 15u] = level[dibit & 3u];
    m->symbols++;
    return emit(m, out);
}

size_t ysf_mod_flush(ysf_mod *m, int16_t out[16])
{
    size_t w = 0;
    for (unsigned i = 0; i < SPAN; i++) {
        m->sym[m->symbols & 15u] = 0;
        m->symbols++;
        w += emit(m, out + w);
    }
    return w;
}

/* --- Receive --- */
#define SPS_Q16 ((int64_t)YSF_FS * 65536 / YSF_RS)   /* 5/3 samples */
/* Acquisition: the first symbols after ysf_demod_init / ysf_demod_reacquire
 * set the offset and the outer level and pull the timing in with a fast loop;
 * after them the loops slow down, since on data Gardner's self-noise
 * jitters a fast loop. YSF has no preamble: acquisition runs on the frame
 * sync itself (D471C9634D: -3 +3 +3 +1 +3 -3 +1 +3 ...), so the acquisition
 * differs from NXDN's in three places:
 * - the offset seeds at zero, not at the mean of the first four symbols:
 *   the sync's first symbols are unbalanced data, and their mean is data,
 *   not offset (seeding at the mean puts the +1 symbols on the decision
 *   boundary). The offset is then tracked decision-directed, fast, while
 *   acquiring. The outer level seeds from the mean magnitude around zero.
 * - Gardner stays off until the levels are seeded (four symbols): before
 *   that its terms are meaningless and only kick the timing grid around.
 * - the timing loop is gentler than NXDN's (acquisition shift 5, tracking
 *   shift 10, error clamped to 1<<16): at 1.67 samples per symbol the
 *   saturated NXDN gains bang-bang the phase by up to 0.25 samples a
 *   symbol, which the matched filter cannot absorb. */
/* Integral gain of the gated timing loop: holds +-200 ppm */
#define GATE_KI 64
enum { AMP_MIN = 64, ACQ_SYMBOLS = 32, TIMING_ACQ_SHIFT = 5, TIMING_TRACK_SHIFT = 10, ONSET_GUARD = ACQ_SYMBOLS };

void ysf_demod_init(ysf_demod *d)
{
    memset(d, 0, sizeof *d);
    /* Unlike NXDN (whose preamble absorbs it), YSF has no preamble: the first
     * symbols are the frame sync, so the first symbol instant is sample 0 and
     * no symbol is skipped. The first few matched-filter outputs use
     * zero-padded history (silence before the carrier), which the fast
     * acquisition absorbs. */
    d->t_on = 0;
    d->amp = 0;
}

void ysf_demod_reacquire(ysf_demod *d)
{
    /* A new transmission starts now: fast acquisition again, and the symbol
     * grid restarts at the current sample -- no symbol is skipped. That
     * restart is what makes YSF acquisition possible at all: YSF has no
     * preamble, the first symbols are the frame sync, and a grid left running
     * through the preceding noise would first evaluate an instant ~20 symbols
     * into the carrier, past the whole sync. */
    d->symbols = 0;
    d->t_on = (int64_t)d->count << 16;
    d->prev_on = 0;
    d->fit = 0;
}

/* Matched filter at instant t (samples, Q16) */
static int32_t mf(const ysf_demod *d, int64_t t)
{
    int32_t i = (int32_t)(t >> 16);
    unsigned ph = (unsigned)((t & 0xFFFF) * YSF_RX_PHASES >> 16);
    const int16_t *h = ysf_rx_filter[ph];
    int32_t acc = 0;
    for (int m = -YSF_RX_HALF; m <= YSF_RX_HALF; m++) acc += (int32_t)d->ring[(uint32_t)(i + m) & 63u] * h[m + YSF_RX_HALF];
    return acc >> 14;
}

static uint8_t slice(const ysf_demod *d, int32_t y)
{
    int32_t v = y - d->dc, a = d->amp;
    if (v > a) return 1;          /* +3 */
    if (v > 0) return 0;          /* +1 */
    if (v > -a) return 2;         /* -1 */
    return 3;                     /* -3 */
}

int32_t ysf_demod_soft(const ysf_demod *d)
{
    int32_t a = d->amp > AMP_MIN ? d->amp : AMP_MIN;
    return (int32_t)(((int64_t)(d->prev_on - d->dc) << 9) / a);   /* the outer level (2 x amp / ... ) lands near 3 x 256 */
}

/* --- Frame sync in the samples --- */
enum { SYNC_SYMBOLS = 20, FINE_SPS = 5, SYNC_FINE = (SYNC_SYMBOLS - 1) * FINE_SPS };
#define SYNC_FIT 0.80f       /* squared correlation: 0.9 */
#define MM_ACQ 40            /* timing gains, symbols of the first ones .. */
#define MM_TRACK 120         /* .. and of the others */
#define MM_ACQ_SYMBOLS 200

void ysf_demod_aid_init(ysf_demod *d)
{
    d->sync_aid = true;
    d->sync_free = true;
    d->track_drift = true;
}

/* A match is complete: take its timing and levels. Returns the number of
 * dibits already out that are decided again. */
static uint32_t sync_take(ysf_demod *d)
{
    int64_t last = ((int64_t)d->best_at << 16) / 3;
    int64_t first = last - (SYNC_SYMBOLS - 1) * SPS_Q16;
    uint32_t redo = 0;

    d->best_fit = 0.0f;
    if (d->sync_free) {
        if (d->t_on > first)
            redo = (uint32_t)((d->t_on - first + SPS_Q16 / 2) / SPS_Q16);
        d->t_on = first;
        d->dc = d->best_dc;
        d->outer = d->best_outer;
        d->prev_lv = 0;
        d->prev_on = d->dc;
        d->symbols = ACQ_SYMBOLS;
        d->fit = 0;
        d->gate_drift = 0;
        d->drift_acc = 0;
        d->onset_hold = 480;
        d->sync_free = false;
        return redo;
    }
    /* In a call: only what the grid can be off by, not another place */
    int64_t off = (last - d->t_on) % SPS_Q16;
    if (off > SPS_Q16 / 2) off -= SPS_Q16;
    if (off < -SPS_Q16 / 2) off += SPS_Q16;
    if (off < SPS_Q16 / 3 && off > -SPS_Q16 / 3) {
        d->t_on += off / 2;
        d->dc += (d->best_dc - d->dc) / 2;
        d->outer += (d->best_outer - d->outer) / 2;
    }
    return 0;
}

/* The newest sample is in the ring: three more instants, and the match of
 * the twenty symbols that end at each. Returns as sync_take(). */
static uint32_t sync_search(ysf_demod *d)
{
    /* D471C9634D, units of 900 Hz */
    static const int8_t s[SYNC_SYMBOLS] = { -3, 3, 3, 1, 3, -3, 1, 3, -3, 1,
                                            -1, 3, 3, -1, 1, -3, 3, 1, -3, 3 };
    static const int32_t sum = 12, sq = 124;
    int32_t at = (int32_t)(d->count - 1 - YSF_RX_HALF) * 3;
    uint32_t redo = 0;

    if (d->count < 64) return 0;
    for (int p = 0; p < 3; p++, at++) {
        d->fine[at & 127] = mf(d, ((int64_t)at * 65536 + 2) / 3);
        int64_t yy = 0, sy = 0;
        int32_t y = 0;
        for (int k = 0; k < SYNC_SYMBOLS; k++) {
            int32_t v = d->fine[(at - SYNC_FINE + k * FINE_SPS) & 127];
            y += v;
            yy += (int64_t)v * v;
            sy += (int64_t)v * s[k];
        }
        /* Times 20: sums of squares about the means */
        float cyy = (float)(yy * SYNC_SYMBOLS - (int64_t)y * y);
        float csy = (float)(sy * SYNC_SYMBOLS - (int64_t)y * sum);
        float css = (float)(sq * SYNC_SYMBOLS - sum * sum);
        float fit = (cyy > 0.0f) ? csy * csy / (cyy * css) : 0.0f;
        if (fit > SYNC_FIT && fit > d->best_fit) {
            float g = csy / css;   /* one unit of 900 Hz */
            int32_t outer = (int32_t)(3.0f * (g < 0.0f ? -g : g));
            if (outer > AMP_MIN) {
                d->best_fit = fit;
                d->best_at = at;
                d->best_outer = outer;
                d->best_dc = (int32_t)(((float)y - g * (float)sum) / SYNC_SYMBOLS);
            }
        } else if (d->best_fit > 0.0f && at - d->best_at >= FINE_SPS) {
            redo += sync_take(d);
        }
    }
    return redo;
}

size_t ysf_demod_samples(ysf_demod *d, const int16_t *in, size_t n, uint8_t *dibits, size_t cap)
{
    size_t w = 0;
    d->sync_redo = 0;
    for (size_t s = 0; s < n; s++) {
        d->ring[d->count & 63u] = ysf_hpf_inverse_step(&d->post, ysf_deemph_inverse_step(&d->deemph, in[s]));
        d->count++;
        if (d->sync_aid) {
            uint32_t redo = sync_search(d);
            if (redo > w) {
                d->sync_redo = (uint16_t)(d->sync_redo + redo - w);
                redo = (uint32_t)w;
            }
            w -= redo;
        }
        /* every instant whose filter span is now in the ring */
        while (w < cap && (d->t_on >> 16) + YSF_RX_HALF <= (int64_t)d->count - 1) {
            int32_t on = mf(d, d->t_on);
            int32_t mid = mf(d, d->t_on - SPS_Q16 / 2);
            /* Levels. The fourth symbol seeds the offset (zero: the sync's
             * first symbols are unbalanced data, and their mean is data, not
             * offset) and the outer level (+-3 units) from the mean magnitude
             * of the first four symbols around zero. While acquiring, the
             * offset is decision directed, fast; then both are decision
             * directed, slow: the offset moves by the symbol's distance from
             * its ideal level, the outer level follows the outer symbols'
             * magnitude. The threshold between the inner and outer levels
             * sits at 2/3 of it. */
            static const int8_t lv[4] = { 1, 3, -1, -3 };
            unsigned shift = d->symbols < ACQ_SYMBOLS ? 3 : d->symbols < 400 ? 5 : 6;
            d->last4[d->symbols & 3u] = on;
            if (d->symbols == 3) {
                d->dc = 0;
                int32_t m = 0;
                for (unsigned k = 0; k < 4; k++) m += d->last4[k] > 0 ? d->last4[k] : -d->last4[k];
                d->outer = m / 4;
            }
            int32_t dev = on - d->dc, mag = dev < 0 ? -dev : dev;
            d->amp = d->outer * 2 / 3;
            uint8_t sym = slice(d, on);
            dibits[w++] = sym;
            int32_t miss = on - (d->dc + lv[sym] * d->outer / 3);
            bool outside = d->gate_period != 0 &&
                           (d->sym_total - d->gate_start) % d->gate_period >= d->gate_len;
            d->sym_total++;
            if (outside) {
                /* How well the other slot fits the levels: a carrier, or noise */
                d->fit_other += ((miss < 0 ? -miss : miss) - d->fit_other) >> 4;
                if (d->gate_hold) {
                    /* Decide, but learn nothing. The timing keeps the
                     * drift the loop was correcting */
                    d->t_on += SPS_Q16 - d->gate_drift;
                    d->prev_on = on;
                    continue;
                }
            }
            if (d->symbols >= 4) {
                if (d->symbols < ACQ_SYMBOLS) {
                    d->dc += miss >> shift;
                    if (mag * 2 > d->outer) d->outer += (mag - d->outer) >> shift;
                } else {
                    d->dc += miss >> shift;
                    if (sym == 1 || sym == 3) d->outer += (mag - d->outer) >> shift;
                }
            }
            /* How well the symbols sit on their levels: the mean distance from the decided level.
             * A signal sits close (a few percent of the outer level at a usable C/N); noise
             * spreads evenly between the levels, a sixth of the outer level on average */
            d->fit += ((miss < 0 ? -miss : miss) - d->fit) >> 3;
            /* The radio's receive audio has no squelch edge. While the caller hunts for sync (on
             * noise, or before a carrier) and, after an acquisition, the symbols still don't sit
             * on their levels (the mean distance over 1/7 of the outer level: noise 1/6, a signal
             * at 6 dB C/N 1/9), the levels and timing are acquired again. A transmission that
             * starts is met by an acquisition within 32 symbols, inside its first frame
             * (docs/ysf-c4fm.md, joining a call) */
            if (d->onset_hold > 0) {
                d->onset_hold--;
            } else if (d->onset_reacquire && d->symbols >= ONSET_GUARD && d->fit * 7 > d->outer) {
                /* Same restart as ysf_demod_reacquire: the grid has to
                 * begin at this sample. Leaving it running is why the
                 * call only opened after about a second. */
                d->symbols = 0;
                d->fit = 0;
                d->prev_on = 0;
                /* A slotted caller counts symbols to find the next
                 * burst: the grid keeps running, one symbol per period */
                if (!d->onset_keep_grid)
                    d->t_on = (int64_t) d->count << 16;
                d->onsets++;
            }
            /* Gardner, (y_k - y_k-1) * y_k-1/2 normalized by the level squared, on the symbol
             * pairs that cross the offset only. Between two symbols of the same sign the
             * mid-sample sits near a peak and its term cancels the crossings' on average.
             * Gated until the levels are seeded: before that the terms are meaningless and
             * only kick the timing grid around. */
            int32_t a = d->amp > AMP_MIN ? d->amp : AMP_MIN;
            int64_t e = d->symbols >= 4 && (on > d->dc) != (d->prev_on > d->dc) ? (int64_t)(on - d->prev_on) * (mid - d->dc) : 0;
            int64_t norm = e * 65536 / ((int64_t)a * a);
            if (norm > (1 << 16)) norm = 1 << 16;
            if (norm < -(1 << 16)) norm = -(1 << 16);
            d->last_error = (int32_t)norm;
            int32_t corr = (int32_t)(norm >> (d->symbols < ACQ_SYMBOLS ? TIMING_ACQ_SHIFT : TIMING_TRACK_SHIFT));
            if (d->sync_aid && d->symbols >= ACQ_SYMBOLS) {
                /* Mueller and Muller: a sample taken late, by a part x of a
                 * symbol, gives -10 x on average (levels +-1, +-3) */
                int32_t o = d->outer > AMP_MIN ? d->outer : AMP_MIN;
                int64_t mm = (int64_t)(d->prev_lv * (on - d->dc) - lv[sym] * (d->prev_on - d->dc)) * 3 * 65536 / o;
                if (mm > (6 << 16)) mm = 6 << 16;
                if (mm < -(6 << 16)) mm = -(6 << 16);
                corr = (int32_t)(-mm / (d->symbols < MM_ACQ_SYMBOLS ? MM_ACQ : MM_TRACK));
            }
            d->prev_lv = lv[sym];
            d->t_on += SPS_Q16 - corr;
            /* Gated, the loop sees half the symbols: an integral term
             * holds the clock offset between the two radios, applied
             * on every symbol */
            if (d->gate_period != 0 || d->track_drift) {
                d->t_on -= d->gate_drift;
                if (d->symbols >= ACQ_SYMBOLS) {
                    /* corr / GATE_KI, the remainders kept: a slow
                     * loop's corrections are mostly below GATE_KI */
                    d->drift_acc += corr;
                    d->gate_drift += d->drift_acc / GATE_KI;
                    d->drift_acc %= GATE_KI;
                }
                if (d->gate_drift > SPS_Q16 / 256) d->gate_drift = SPS_Q16 / 256;
                if (d->gate_drift < -SPS_Q16 / 256) d->gate_drift = -SPS_Q16 / 256;
            }
            d->prev_on = on;
            d->symbols++;
        }
    }
    return w;
}
