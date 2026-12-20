/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Microphone level of the digital voice modes (core/mic_agc.c): speech
 * peaks at about -3 dBFS whatever the microphone gives, never clipped,
 * pauses and noise not pumped up.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

extern "C" {
#include "core/mic_agc.h"
}

static const double FS = 32767.0;

static double dbfs(double v)
{
    return 20.0 * std::log10(v / FS);
}

/*
 * Speech-like signal: syllables of 200 ms (voiced, 140 Hz and its
 * harmonics, rising and falling) separated by 100 ms pauses, peaks at
 * peak_dbfs, with noise floor at noise_dbfs.
 */
static std::vector<int16_t> speech(double seconds, double peak_dbfs,
                                   double noise_dbfs, unsigned seed)
{
    size_t n = (size_t) (seconds * 8000);
    std::vector<double> x(n);
    double peak = 0;

    for (size_t i = 0; i < n; i++) {
        double t = i / 8000.0;
        double ph = std::fmod(t, 0.3);
        double env = ph < 0.2 ? std::sin(M_PI * ph / 0.2) : 0.0;
        double v = 0;

        for (int h = 1; h <= 12; h++)
            v += std::sin(2 * M_PI * 140 * h * t + h * 0.7) / h;
        x[i] = env * v;
        peak = std::fmax(peak, std::fabs(x[i]));
    }
    std::srand(seed);
    std::vector<int16_t> out(n);
    double a = FS * std::pow(10, peak_dbfs / 20) / peak;
    double na = FS * std::pow(10, noise_dbfs / 20);

    for (size_t i = 0; i < n; i++) {
        double r = (std::rand() / (double) RAND_MAX - 0.5) * 2 * na;
        double v = x[i] * a + r;

        out[i] = (int16_t) std::lround(std::fmax(-32768, std::fmin(32767, v)));
    }
    return out;
}

static std::vector<int16_t> run(micAgc_t *agc, std::vector<int16_t> x)
{
    for (size_t i = 0; i + 160 <= x.size(); i += 160)
        mic_agc_process(agc, &x[i], 160);
    return x;
}

static double peak_of(const std::vector<int16_t> &x, size_t from, size_t to)
{
    double p = 0;

    for (size_t i = from; i < to; i++)
        p = std::fmax(p, std::fabs((double) x[i]));
    return p;
}

TEST_CASE("Mic AGC brings weak and loud speech to -3 dBFS", "[mic][agc]")
{
    const double levels[] = { -30, -26, -24, -18, -12, -6, 0 };

    for (double lv : levels) {
        micAgc_t agc;

        mic_agc_init(&agc);
        std::vector<int16_t> y = run(&agc, speech(8, lv, -60, 1));
        /* Settled: the last 3 seconds */
        double p = peak_of(y, 5 * 8000, y.size());

        INFO("input peaks " << lv << " dBFS, output peaks " << dbfs(p)
                            << " dBFS, gain " << agc.gain_q8 / 256.0);
        if (lv >= -27) {
            REQUIRE(dbfs(p) > -4.5);
        } else {
            /* +24 dB at most: -30 dBFS comes out at -6 dBFS */
            REQUIRE(dbfs(p) > -7);
            REQUIRE(agc.gain_q8 == MIC_AGC_MAX_Q8);
        }
        REQUIRE(dbfs(p) < -2.0);
        /* Never clipped, from the first frame on */
        REQUIRE(peak_of(y, 0, y.size()) < 32700);
    }
}

TEST_CASE("Mic AGC does not pump up pauses and noise", "[mic][agc]")
{
    micAgc_t agc;

    mic_agc_init(&agc);
    /* Five seconds of room noise only, -50 dBFS */
    std::vector<int16_t> x = speech(5, -200, -50, 2);
    std::vector<int16_t> y = run(&agc, x);

    REQUIRE(agc.gain_q8 == MIC_AGC_START_Q8);
    REQUIRE(peak_of(y, 0, y.size()) < 2 * peak_of(x, 0, x.size()) + 2);
}
