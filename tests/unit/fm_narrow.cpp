/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

extern "C" {
#include "core/fm_narrow.h"
}

static const int FS = 48000;
static const int DELAY = FM_NARROW_BLOCK * FM_NARROW_AHEAD;

/*
 * Speech-like: 200 ms syllables of a 140 Hz voice, formants moving, of
 * levels 0 to -18 dB, 60 ms gaps, over a little noise.
 */
static std::vector<int16_t> speech(double amp, double seconds)
{
    static const double level[] = { 0.4, 1.0, 0.25, 0.6, 0.125, 0.8, 0.3 };
    std::vector<int16_t> v((size_t)(seconds * FS));

    srand(1);
    for (size_t n = 0; n < v.size(); n++) {
        double t = (double)n / FS;
        int syl = (int)(t / 0.26);
        double u = t - syl * 0.26;
        double s = 0;

        if (u < 0.2) {
            double f1 = 500 + 60 * (syl % 5), f2 = 1500 + 200 * (syl % 4);

            for (int h = 1; h * 140 < 3500; h++) {
                double f = h * 140;
                double a = std::exp(-std::pow((f - f1) / 200, 2))
                         + 0.4 * std::exp(-std::pow((f - f2) / 250, 2));
                s += a * std::sin(2 * M_PI * f * t + h * h);
            }
            s *= level[syl % 7] * std::sin(M_PI * u / 0.2) / 3.0;
        }
        s += ((double)rand() / RAND_MAX - 0.5) * 0.004;
        v[n] = (int16_t)std::lround(s * amp);
    }
    return v;
}

/* An independent transmitter: deviation of the samples, any unit */
static std::vector<double> deviation(const std::vector<int16_t> &v)
{
    /* 129 taps: 300 to 2500 Hz, times the pre-emphasis f / 1 kHz */
    std::vector<double> h(129), y(v.size());

    for (int i = 0; i < 129; i++) {
        double w = 0.54 + 0.46 * std::cos(M_PI * (i - 64) / 64.0);

        for (int f = 300; f <= 2500; f += 50)
            h[i] += w * f / 1000.0 * 100.0 / FS
                  * std::sin(2 * M_PI * f * (i - 64) / FS);
    }
    for (size_t n = 129; n < v.size(); n++)
        for (int i = 0; i < 129; i++)
            y[n] += h[i] * v[n - i];
    return y;
}

static double peakOf(const std::vector<double> &v)
{
    double p = 0;

    for (double x : v)
        p = std::max(p, std::fabs(x));
    return p;
}

static double rmsOf(const std::vector<double> &v)
{
    double e = 0;

    for (double x : v)
        e += x * x;
    return std::sqrt(e / v.size());
}

static std::vector<int16_t> level(const std::vector<int16_t> &v)
{
    static struct fmNarrowTx s;
    std::vector<int16_t> out;

    fmNarrow_reset(&s);
    for (int16_t x : v)
        out.push_back(fmNarrow_tx(&s, x));
    return out;
}

TEST_CASE("6.25 kHz TX: more mean deviation, no more peak", "[fm_narrow]")
{
    /* Soft voice, normal voice, almost the whole range of the codec */
    for (double amp : { 1500.0, 9000.0, 30000.0 }) {
        std::vector<int16_t> in = speech(amp, 4);
        std::vector<double> before = deviation(in);
        std::vector<double> after = deviation(level(in));

        REQUIRE(peakOf(after) <= peakOf(before));
        REQUIRE(20 * std::log10(rmsOf(after) / rmsOf(before)) > 3.0);
    }
}

TEST_CASE("6.25 kHz TX: a shout after soft speech keeps its peak",
          "[fm_narrow]")
{
    std::vector<int16_t> in = speech(1500, 2);
    std::vector<int16_t> loud = speech(30000, 2);

    in.insert(in.end(), loud.begin(), loud.end());
    REQUIRE(peakOf(deviation(level(in))) <= peakOf(deviation(in)));
}

TEST_CASE("6.25 kHz TX: pauses are not raised", "[fm_narrow]")
{
    std::vector<int16_t> in = speech(9000, 2);
    size_t end = in.size();

    /* 1.5 s of room noise 45 dB below the voice */
    for (int i = 0; i < FS * 3 / 2; i++)
        in.push_back((int16_t)(rand() % 21 - 10));
    std::vector<int16_t> out = level(in);
    for (size_t n = end + FS / 2; n < out.size(); n++)
        REQUIRE(std::abs(out[n]) <= std::abs(in[n - DELAY]) + 1);
}

TEST_CASE("6.25 kHz TX: silence stays silent, overs start afresh",
          "[fm_narrow]")
{
    struct fmNarrowTx s;

    fmNarrow_reset(&s);
    for (int i = 0; i < FS / 10; i++)
        REQUIRE(fmNarrow_tx(&s, 0) == 0);
    for (int i = 0; i < 1000; i++)
        fmNarrow_tx(&s, 32767);
    fmNarrow_reset(&s);
    for (int i = 0; i < DELAY; i++)
        REQUIRE(fmNarrow_tx(&s, 0) == 0);
}

TEST_CASE("6.25 kHz RX: 7 dB more, never clipped", "[fm_narrow]")
{
    int16_t last = -32768;

    REQUIRE(fmNarrow_rx(0) == 0);
    REQUIRE(std::abs(fmNarrow_rx(1000) - 2238) <= 1);
    REQUIRE(std::abs(fmNarrow_rx(-10000) + 22387) <= 3);
    /* Always rising, also near full scale: bent, not cut */
    for (int x = -32768; x <= 32767; x += 64) {
        int16_t y = fmNarrow_rx((int16_t)x);

        REQUIRE(y >= last);
        last = y;
    }
    REQUIRE(fmNarrow_rx(32767) > fmNarrow_rx(24000));
}
