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
    REQUIRE(mic_gain_q12(13) == MIC_GAIN_UNITY);
    REQUIRE(mic_gain_q12(-13) == MIC_GAIN_UNITY);
    REQUIRE(mic_gain_q12(-128) == MIC_GAIN_UNITY);

    mic_gain_set_db(3);
    REQUIRE(mic_gain_db() == 3);
    mic_gain_set_db(MIC_GAIN_MAX_DB + 1);
    REQUIRE(mic_gain_db() == 0);
    mic_gain_set_db(MIC_GAIN_MIN_DB);
    REQUIRE(mic_gain_db() == MIC_GAIN_MIN_DB);
    mic_gain_set_db(0);

    mic_gain_dig_set_db(MIC_GAIN_DIG_MAX_DB);
    REQUIRE(mic_gain_dig_db() == MIC_GAIN_DIG_MAX_DB);
    mic_gain_dig_set_db(MIC_GAIN_DIG_MAX_DB + 1);
    REQUIRE(mic_gain_dig_db() == 0);
    mic_gain_dig_set_db(MIC_GAIN_DIG_MIN_DB);
    REQUIRE(mic_gain_dig_db() == MIC_GAIN_DIG_MIN_DB);
    mic_gain_dig_set_db(0);
    /* Independent of each other */
    mic_gain_set_db(-4);
    REQUIRE(mic_gain_dig_db() == 0);
    mic_gain_set_db(0);
}

TEST_CASE("Mic Gain Dig 0 dB leaves the samples bit for bit", "[mic][gain]")
{
    std::vector<int16_t> x(4000);

    srand(11);
    for (auto &v : x)
        v = (int16_t) ((rand() & 0xffff) - 32768);
    x[0] = -32768;
    x[1] = 32767;
    std::vector<int16_t> y = x;
    mic_gain_apply_soft(y.data(), y.size(), 0);
    REQUIRE(y == x);
}

TEST_CASE("Mic Gain Dig soft limiter never clips nor wraps", "[mic][gain]")
{
    for (int db = 1; db <= MIC_GAIN_DIG_MAX_DB; db++) {
        int32_t q = mic_gain_q12((int8_t) db);
        int prev = -32768;

        for (int s = -32768; s <= 32767; s++) {
            int y = mic_gain_sample_soft((int16_t) s, q);

            REQUIRE(y >= prev); /* monotonic */
            REQUIRE((s >= 0) == (y >= 0));
            REQUIRE(y <= 32767);
            REQUIRE(y >= -32767);
            prev = y;
        }
        /* Full scale in: bent below full scale out */
        REQUIRE(mic_gain_sample_soft(32767, q) < 32767);
    }
    /* Linear below the knee: 1000 at +12 dB is ~3981 */
    REQUIRE(mic_gain_sample_soft(1000, mic_gain_q12(12)) == 3980);
    REQUIRE(mic_gain_sample_soft(-1000, mic_gain_q12(-12)) == -252);
}

/* Speech RMS after the AGC and Mic Gain Dig, settled, dB */
static double dig_rms(int8_t db)
{
    const size_t n = 8000 * 8;
    std::vector<int16_t> x = speech(n, 3000, 5);
    micAgc_t s;
    double sum = 0;

    mic_agc_init(&s);
    for (size_t i = 0; i + 160 <= n; i += 160) {
        mic_agc_process(&s, &x[i], 160);
        mic_gain_apply_soft(&x[i], 160, db);
    }
    for (size_t i = n / 2; i < n; i++)
        sum += (double) x[i] * x[i];
    return 10 * std::log10(sum / (n / 2));
}

TEST_CASE("Mic Gain Dig moves the level after the AGC", "[mic][gain][agc]")
{
    double ref = dig_rms(0);

    /* The AGC does not undo it: about the dB asked, less above 0 dB
     * where the limiter bends the peaks */
    REQUIRE(std::fabs(dig_rms(-6) - ref + 6) < 0.5);
    REQUIRE(std::fabs(dig_rms(-12) - ref + 12) < 0.5);
    REQUIRE(dig_rms(6) - ref > 4.0);
    REQUIRE(dig_rms(12) - ref > 6.0);
}
