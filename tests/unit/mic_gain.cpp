/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Microphone gain of the settings (core/mic_gain.c): 0 dB leaves every
 * sample as it was, the other gains are what they say and saturate at full
 * scale, and the digital voice AGC follows the gain with its target.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

extern "C" {
#include "core/mic_agc.h"
#include "core/mic_gain.h"
}

/* Voiced syllables with pauses, peaks near peak (8 kHz) */
static std::vector<int16_t> speech(size_t n, double peak, unsigned seed)
{
    std::vector<int16_t> x(n);

    srand(seed);
    for (size_t i = 0; i < n; i++) {
        double t = i / 8000.0;
        double env = std::fmod(t, 0.3) < 0.2
                         ? std::sin(M_PI * std::fmod(t, 0.3) / 0.2)
                         : 0.0;
        double v = 0.6 * std::sin(2 * M_PI * 140 * t)
                 + 0.3 * std::sin(2 * M_PI * 280 * t)
                 + 0.1 * std::sin(2 * M_PI * 420 * t);
        double noise = ((rand() % 201) - 100) * 0.3;

        x[i] = (int16_t) std::lround(peak * env * v + noise);
    }
    return x;
}

static int peak_of(const std::vector<int16_t> &x, size_t from)
{
    int p = 0;

    for (size_t i = from; i < x.size(); i++)
        p = std::max(p, std::abs((int) x[i]));
    return p;
}

TEST_CASE("Mic gain 0 dB leaves every sample bit for bit", "[mic][gain]")
{
    REQUIRE(mic_gain_q12(0) == MIC_GAIN_UNITY);
    for (int s = -32768; s <= 32767; s++)
        REQUIRE(mic_gain_sample((int16_t) s, MIC_GAIN_UNITY) == s);

    std::vector<int16_t> x(4000);
    srand(7);
    for (auto &v : x)
        v = (int16_t) ((rand() & 0xffff) - 32768);
    x[0] = -32768;
    x[1] = 32767;
    std::vector<int16_t> y = x;
    mic_gain_apply(y.data(), y.size(), 0);
    REQUIRE(y == x);
}

TEST_CASE("Mic gain factors are what their dB say", "[mic][gain]")
{
    for (int db = MIC_GAIN_MIN_DB; db <= MIC_GAIN_MAX_DB; db++) {
        double want = 4096.0 * std::pow(10.0, db / 20.0);

        REQUIRE(std::fabs(mic_gain_q12((int8_t) db) - want) <= 0.5);
    }
}

TEST_CASE("Mic gain saturates at full scale, never wraps", "[mic][gain]")
{
    for (int db = 1; db <= MIC_GAIN_MAX_DB; db++) {
        int32_t q = mic_gain_q12((int8_t) db);
        int prev = -32768;

        REQUIRE(mic_gain_sample(32767, q) == 32767);
        REQUIRE(mic_gain_sample(-32768, q) == -32768);
        /* Monotonic and sign kept over the whole range */
        for (int s = -32768; s <= 32767; s++) {
            int y = mic_gain_sample((int16_t) s, q);

            REQUIRE(y >= prev);
            REQUIRE((s >= 0) == (y >= 0));
            prev = y;
        }
    }
    /* Below full scale the gain is linear: 1000 at +6 dB is ~1995 */
    REQUIRE(mic_gain_sample(1000, mic_gain_q12(6)) == 1995);
    REQUIRE(mic_gain_sample(-1000, mic_gain_q12(-6)) == -502);
}

TEST_CASE("Mic gain out of range counts as 0 dB", "[mic][gain]")
{
    REQUIRE(mic_gain_q12(MIC_GAIN_MAX_DB + 1) == MIC_GAIN_UNITY);
    REQUIRE(mic_gain_q12(MIC_GAIN_MIN_DB - 1) == MIC_GAIN_UNITY);
    REQUIRE(mic_gain_q12(-128) == MIC_GAIN_UNITY);
    REQUIRE(mic_gain_agc_target(99) == MIC_AGC_TARGET);

    mic_gain_set_db(3);
    REQUIRE(mic_gain_db() == 3);
    mic_gain_set_db(40);
    REQUIRE(mic_gain_db() == 0);
    mic_gain_set_db(MIC_GAIN_MIN_DB);
    REQUIRE(mic_gain_db() == MIC_GAIN_MIN_DB);
    mic_gain_set_db(0);
}

TEST_CASE("Mic gain 0 dB leaves the digital voice AGC bit for bit",
          "[mic][gain][agc]")
{
    REQUIRE(mic_gain_agc_target(0) == MIC_AGC_TARGET);

    std::vector<int16_t> a = speech(8000 * 6, 3000, 3);
    std::vector<int16_t> b = a;
    micAgc_t s1, s2;

    mic_agc_init(&s1);
    mic_agc_init(&s2);
    for (size_t i = 0; i + 160 <= a.size(); i += 160) {
        mic_agc_process(&s1, &a[i], 160);
        mic_agc_process_target(&s2, &b[i], 160, mic_gain_agc_target(0));
        REQUIRE(s1.gain_q8 == s2.gain_q8);
    }
    REQUIRE(a == b);
}

TEST_CASE("Digital voice AGC follows the mic gain", "[mic][gain][agc]")
{
    const size_t n = 8000 * 8;
    int peaks[3];
    const int8_t gains[3] = { MIC_GAIN_MIN_DB, 0, MIC_GAIN_MAX_DB };

    for (int k = 0; k < 3; k++) {
        std::vector<int16_t> x = speech(n, 3000, 5);
        micAgc_t s;

        mic_agc_init(&s);
        for (size_t i = 0; i + 160 <= n; i += 160)
            mic_agc_process_target(&s, &x[i], 160,
                                   mic_gain_agc_target(gains[k]));
        /* Settled: the last 4 s */
        peaks[k] = peak_of(x, n / 2);
    }
    /* 0 dB: about -3 dBFS; -6 dB: 6 dB lower */
    REQUIRE(std::fabs(20 * std::log10(peaks[0] / (double) peaks[1]) + 6)
            < 1.0);
    /* +6 dB: louder, bent below full scale by the limiter */
    REQUIRE(peaks[2] > peaks[1]);
    REQUIRE(peaks[2] < 32767);
}
