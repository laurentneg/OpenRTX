/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/m17_level.h"
#include "core/mic_gain.h"

/* Input peak under which the gain does not rise */
#define TX_GATE 60
#define RX_GATE 100

void m17_txLevel_init(m17TxLevel_t *st, uint16_t base)
{
    st->base = base;
    st->agc.gain_q8 = (int32_t) base << 8;
    mic_noise_init(&st->noise);
}

void m17_txLevel(m17TxLevel_t *st, int16_t *pcm)
{
    const micAgcLimits_t limits = {
        .target = MIC_AGC_TARGET,
        .gate = TX_GATE,
        .min_q8 = MIC_AGC_MIN_Q8,
        .max_q8 = ((int32_t) st->base << 8) * 4,
    };
    float from_db, to_db;
    bool speech = mic_noise_process(&st->noise, pcm, &from_db, &to_db);

    mic_agc_process_limits(&st->agc, &limits, pcm, MIC_NOISE_FRAME, speech);
    if (mic_noise_on())
        mic_noise_apply(pcm, from_db, to_db);
    mic_gain_apply_soft(pcm, MIC_NOISE_FRAME, mic_gain_dig_db());
}

void m17_rxLevel_init(micAgc_t *agc)
{
    /* +12 dB: a quiet voice is heard at once, a loud one lowers it */
    agc->gain_q8 = 1024;
}

void m17_rxLevel(micAgc_t *agc, int16_t *pcm, size_t n)
{
    static const micAgcLimits_t limits = {
        .target = M17_RX_TARGET,
        .gate = RX_GATE,
        .min_q8 = MIC_AGC_MIN_Q8,
        .max_q8 = MIC_AGC_MAX_Q8,
    };

    mic_agc_process_limits(agc, &limits, pcm, n, true);
}
