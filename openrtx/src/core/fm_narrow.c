/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/fm_narrow.h"
#include <math.h>
#include <string.h>

#define MAX_DB     12.0f  /* most gain */
#define SLOPE      0.833f /* 1 - 1/6: 6 dB below the peaks become 1 dB */
#define MARGIN_DB  1.2f   /* the peaks end this much below where they were */
#define SPEECH_DB  -20.0f /* above, relative to the peaks: speech */
#define FADE_DB    -24.0f /* below, less and less gain ... */
#define NOISE_DB   -34.0f /* ... to none: pauses are not raised */
#define RELEASE    0.9672f  /* envelope, 30 ms, per block */
#define PEAK_DECAY 0.99988f /* 1 dB/s, while speaking */
#define RISE_DB    1.0f     /* per block; the gain falls at once */

/*
 * What the chip does to the voice before the modulator, at 48 kHz: 300 Hz
 * high-pass, 2.5 kHz low-pass (b0, b1, b2, a1, a2), then the pre-emphasis,
 * 1 at 1 kHz.
 */
static const float sosCoef[3][5] = {
    { 0.972613898f, -1.945227797f, 0.972613898f, -1.944477658f, 0.945977936f },
    { 4.834173482e-4f, 9.668346963e-4f, 4.834173482e-4f, -1.460217505f,
      0.5420541178f },
    { 1.0f, 2.0f, 1.0f, -1.686415085f, 0.7809287427f },
};
#define EMPH_B0 6.690947855f
#define EMPH_B1 -6.518042575f
#define EMPH_A1 -0.120198307f

void fmNarrow_reset(struct fmNarrowTx *s)
{
    memset(s, 0, sizeof(*s));
    s->gain = 1.0f;
}

/* Gain for a block whose envelope is r dB from the peaks (r <= 0) */
static float wishedDb(float r)
{
    float db = -r * SLOPE - MARGIN_DB;

    if (db > MAX_DB)
        db = MAX_DB;
    if (r <= NOISE_DB)
        db = 0.0f;
    else if (r < FADE_DB)
        db *= (r - NOISE_DB) / (FADE_DB - NOISE_DB);
    return db;
}

/* A block has come in: the gain at the end of the next one to go out. */
static void blockEnd(struct fmNarrowTx *s)
{
    float r = 0.0f;
    float db;

    s->env = fmaxf(s->top, s->env * RELEASE);
    s->top = 0.0f;
    if (s->peak > 0.0f && s->env > 0.0f)
        r = 20.0f * log10f(s->env / s->peak);
    if (r > SPEECH_DB)
        s->peak *= PEAK_DECAY;
    s->peak = fmaxf(s->peak, s->env);
    if (r > 0.0f)
        r = 0.0f;

    s->want[s->slot] = wishedDb(r);
    s->slot = (uint8_t)((s->slot + 1) % FM_NARROW_AHEAD);

    /* Low enough for every block still waiting, the oldest goes out next */
    db = s->db + RISE_DB;
    for (int i = 0; i < FM_NARROW_AHEAD; i++)
        db = fminf(db, s->want[i]);
    s->db = db;
    s->step = (powf(10.0f, db / 20.0f) - s->gain) / FM_NARROW_BLOCK;
}

int16_t fmNarrow_tx(struct fmNarrowTx *s, int16_t in)
{
    float x = in;
    float y;
    int16_t out = s->delay[s->pos];

    s->delay[s->pos] = in;
    s->pos++;

    for (int i = 0; i < 3; i++) {
        const float *c = sosCoef[i];

        y = c[0] * x + s->sos[i][0];
        s->sos[i][0] = c[1] * x - c[3] * y + s->sos[i][1];
        s->sos[i][1] = c[2] * x - c[4] * y;
        x = y;
    }
    s->emph = EMPH_B0 * x + EMPH_B1 * s->last - EMPH_A1 * s->emph;
    s->last = x;
    s->top = fmaxf(s->top, fabsf(s->emph));

    y = (float)out * s->gain;
    s->gain += s->step;
    if (y > 32767.0f)
        y = 32767.0f;
    if (y < -32768.0f)
        y = -32768.0f;

    if (s->pos % FM_NARROW_BLOCK == 0) {
        blockEnd(s);
        if (s->pos == FM_NARROW_BLOCK * FM_NARROW_AHEAD)
            s->pos = 0;
    }
    return (int16_t)y;
}
