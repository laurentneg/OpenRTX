/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Background noise of the microphone (core/mic_noise.c), before the
 * automatic level: noise turned down between words, words untouched.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

extern "C" {
#include "core/mic_agc.h"
#include "core/mic_noise.h"
}

static const size_t FRAME = MIC_NOISE_FRAME;
/* One second of speech, one second of pause */
static const size_t PERIOD = 100;

static bool in_word(size_t frame)
{
    return frame % PERIOD < PERIOD / 2;
}

/* Voiced sound in the words, noise everywhere (peaks, 16 bit steps) */
static std::vector<int16_t> sound(size_t frames, double voice, double noise)
{
    std::vector<int16_t> x(frames * FRAME);

    std::srand(1);
    for (size_t i = 0; i < x.size(); i++) {
        double v = (std::rand() / (double) RAND_MAX - 0.5) * 2 * noise;

        if (in_word(i / FRAME)) {
            for (int h = 1; h <= 4; h++)
                v += voice / 4 * std::sin(2 * M_PI * 150 * h * i / 8000.0);
        }
        x[i] = (int16_t) std::lround(v);
    }
    return x;
}

static double rms_db(const std::vector<int16_t> &x, size_t frame)
{
    double e = 0;

    for (size_t i = 0; i < FRAME; i++)
        e += (double) x[frame * FRAME + i] * x[frame * FRAME + i];
    return 10 * std::log10(e / FRAME + 1e-9);
}

static std::vector<int16_t> run(std::vector<int16_t> x, bool noise_red)
{
    micAgc_t agc;
    micNoise_t st;

    mic_agc_init(&agc);
    mic_noise_init(&st);
    mic_noise_begin(&st);
    for (size_t i = 0; i < x.size(); i += FRAME) {
        if (noise_red) {
            float from, to;
            bool speech = mic_noise_process(&st, &x[i], &from, &to);

            mic_agc_process_speech(&agc, &x[i], FRAME, speech);
            mic_noise_apply(&x[i], from, to);
        } else {
            mic_agc_process(&agc, &x[i], FRAME);
        }
    }
    return x;
}

TEST_CASE("Mic noise is turned down between words", "[mic][noise]")
{
    std::vector<int16_t> x = sound(1000, 8000, 800);
    std::vector<int16_t> before = run(x, false);
    std::vector<int16_t> after = run(x, true);

    /* The end of a pause, the automatic level had risen on the noise */
    for (size_t p = 4; p < 10; p++) {
        size_t f = p * PERIOD + PERIOD - 3;

        INFO("pause " << p << ": " << rms_db(before, f) << " dB before, "
                      << rms_db(after, f + 1) << " dB after");
        REQUIRE(rms_db(after, f + 1) < rms_db(before, f) - 15);
    }
}

TEST_CASE("Mic noise reduction leaves words whole", "[mic][noise]")
{
    std::vector<int16_t> x = sound(1000, 8000, 800);
    micNoise_t st;

    mic_noise_init(&st);
    mic_noise_begin(&st);
    for (size_t f = 0; f < 1000; f++) {
        std::vector<int16_t> y(x.begin() + f * FRAME,
                               x.begin() + (f + 1) * FRAME);
        float from, to;
        bool speech = mic_noise_process(&st, y.data(), &from, &to);

        if (f == 0)
            continue;
        /* The frame before, sample for sample */
        for (size_t i = 0; i < FRAME; i++)
            REQUIRE(y[i] == x[(f - 1) * FRAME + i]);
        if (in_word(f - 1)) {
            INFO("frame " << f - 1);
            REQUIRE(speech);
            REQUIRE(to == 0.0f);
        }
        REQUIRE(from >= -MIC_NOISE_DEPTH_DB);
    }
}

TEST_CASE("Mic noise reduction at the start of a transmission",
          "[mic][noise]")
{
    std::vector<int16_t> x = sound(20, 8000, 100);
    micNoise_t st;
    float from, to;

    /* Speech at once after power up, nothing known yet */
    mic_noise_init(&st);
    mic_noise_begin(&st);
    for (size_t f = 0; f < 20; f++) {
        mic_noise_process(&st, &x[f * FRAME], &from, &to);
        REQUIRE(from == 0.0f);
        REQUIRE(to == 0.0f);
    }
    /* The next one does not begin with the end of this one */
    mic_noise_begin(&st);
    mic_noise_process(&st, &x[0], &from, &to);
    for (size_t i = 0; i < FRAME; i++)
        REQUIRE(x[i] == 0);
    REQUIRE(from == 0.0f);
}

TEST_CASE("Mic noise gain of 0 dB changes nothing", "[mic][noise]")
{
    std::vector<int16_t> x = sound(1, 30000, 2000);
    std::vector<int16_t> y = x;

    mic_noise_apply(y.data(), 0.0f, 0.0f);
    REQUIRE(y == x);
    mic_noise_apply(y.data(), -15.0f, -15.0f);
    REQUIRE(rms_db(y, 0) < rms_db(x, 0) - 14.5);
    REQUIRE(rms_db(y, 0) > rms_db(x, 0) - 15.5);
}
