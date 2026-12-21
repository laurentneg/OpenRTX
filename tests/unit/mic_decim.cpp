/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <vector>
#include "core/mic_decim.h"

namespace
{
/* RMS at 8 kHz of a full-scale/2 tone at f Hz sampled at 48 kHz, after
 * the decimator, against the tone's own RMS (dB) */
double gainDb(double f, bool decimate)
{
    struct micDecim d;
    micDecim_reset(&d);
    double sq = 0;
    int n = 0;
    for (int i = 0; i < 48000; i++) {
        int16_t x = (int16_t)lrint(16000.0 * sin(2 * M_PI * f * i / 48000));
        micDecim_put(&d, x);
        if (i % 6 != 0 || i < 4800)
            continue;
        double y = decimate ? micDecim_out(&d) : x;
        sq += y * y;
        n++;
    }
    double rms = sqrt(sq / n);
    return 20 * log10(rms / (16000.0 / sqrt(2.0)));
}
} // namespace

TEST_CASE("Microphone decimator keeps speech, stops what would fold in",
          "[mic][dsp]")
{
    /* Speech band flat */
    for (double f : { 300.0, 1000.0, 2000.0, 3000.0, 3300.0 }) {
        INFO("f " << f);
        REQUIRE(fabs(gainDb(f, true)) < 0.2);
    }
    /* What one sample in six folds into the band is gone */
    for (double f : { 4700.0, 6000.0, 9000.0, 12500.0, 17000.0, 23000.0 }) {
        INFO("f " << f);
        REQUIRE(gainDb(f, true) < -55);
        /* without the low-pass it came through whole */
        REQUIRE(gainDb(f, false) > -1);
    }
}

TEST_CASE("Microphone decimator: DC through, full scale without wrap",
          "[mic][dsp]")
{
    struct micDecim d;
    micDecim_reset(&d);
    for (int i = 0; i < 200; i++)
        micDecim_put(&d, 1000);
    REQUIRE(abs(micDecim_out(&d) - 1000) <= 1);

    /* A full-scale square wave: the overshoot is clipped, never wraps */
    micDecim_reset(&d);
    int16_t lo = 0, hi = 0;
    for (int i = 0; i < 4800; i++) {
        micDecim_put(&d, ((i / 24) & 1) ? 32767 : -32768);
        int16_t y = micDecim_out(&d);
        if (i > 200) {
            lo = std::min(lo, y);
            hi = std::max(hi, y);
        }
    }
    REQUIRE(hi > 30000);
    REQUIRE(lo < -30000);
}

namespace
{
/* An 8 kHz tone at f through the interpolator: its level at 48 kHz and
 * that of its first image at 8000 - f (dB against the tone) */
void interpLevels(double f, double *tone, double *image)
{
    struct txInterp t;
    txInterp_reset(&t);
    std::vector<double> y;
    for (int n = 0; n < 8000; n++) {
        txInterp_put(&t, (int16_t)lrint(16000.0 * sin(2 * M_PI * f * n / 8000)));
        for (unsigned p = 0; p < 6; p++)
            y.push_back(txInterp_out(&t, p));
    }
    /* Correlate against both frequencies past the start */
    double l[2];
    double fq[2] = { f, 8000 - f };
    for (int i = 0; i < 2; i++) {
        double re = 0, im = 0;
        size_t cnt = 0;
        for (size_t m = 4800; m < y.size(); m++, cnt++) {
            re += y[m] * cos(2 * M_PI * fq[i] * m / 48000);
            im += y[m] * sin(2 * M_PI * fq[i] * m / 48000);
        }
        double a = 2 * sqrt(re * re + im * im) / cnt;
        l[i] = 20 * log10(a / 16000.0);
    }
    *tone = l[0];
    *image = l[1];
}
} // namespace

TEST_CASE("Transmit interpolator: flat band, no images", "[tx][dsp]")
{
    for (double f : { 300.0, 1200.0, 2400.0, 2880.0, 3300.0 }) {
        double tone, image;
        interpLevels(f, &tone, &image);
        INFO("f " << f << ": tone " << tone << " dB, image " << image << " dB");
        REQUIRE(fabs(tone) < 0.2);
        /* Six samples held: the image at 5.6 kHz was only 7 dB down */
        REQUIRE(image < -55);
    }
}

/*
 * The speaker's 8 kHz streams go through the same interpolator
 * (csk6_codec.c): the images at 8 kHz +- f and 16 kHz +- f stay 55 dB
 * down for the speech band.
 */
TEST_CASE("Speaker interpolator: all images down", "[spk][dsp]")
{
    for (double f : { 300.0, 1000.0, 2000.0, 3000.0, 3300.0 }) {
        struct txInterp t;
        txInterp_reset(&t);
        std::vector<double> y;
        for (int n = 0; n < 8000; n++) {
            txInterp_put(&t, (int16_t)lrint(16000.0 * sin(2 * M_PI * f * n / 8000)));
            for (unsigned p = 0; p < 6; p++)
                y.push_back(txInterp_out(&t, p));
        }
        for (double fi : { f, 8000 - f, 8000 + f, 16000 - f, 16000 + f }) {
            double re = 0, im = 0;
            size_t cnt = 0;
            for (size_t m = 4800; m < y.size(); m++, cnt++) {
                re += y[m] * cos(2 * M_PI * fi * m / 48000);
                im += y[m] * sin(2 * M_PI * fi * m / 48000);
            }
            double l = 20 * log10(2 * sqrt(re * re + im * im) / cnt / 16000.0);
            INFO("tone " << f << " Hz, at " << fi << " Hz: " << l << " dB");
            if (fi == f)
                REQUIRE(fabs(l) < 0.2);
            else
                REQUIRE(l < -55);
        }
    }
}

/*
 * Fed one sample at a time across the codec's 20 ms blocks, the output is
 * one FIR over the whole stream: the six times zero-stuffed input through
 * the impulse response, within one LSB of rounding, no step between blocks.
 */
TEST_CASE("Speaker interpolator: continuous across blocks", "[spk][dsp]")
{
    struct txInterp t;
    std::vector<double> h;

    txInterp_reset(&t);
    for (int n = 0; n < 16; n++) {
        txInterp_put(&t, n == 0 ? 8192 : 0);
        for (unsigned p = 0; p < 6; p++)
            h.push_back(txInterp_out(&t, p) / 8192.0);
    }

    std::mt19937 rng(1);
    std::uniform_int_distribution<int> d(-8000, 8000);
    std::vector<int16_t> x(5 * 160);
    for (auto &v : x)
        v = (int16_t)d(rng);

    txInterp_reset(&t);
    int worst = 0;
    for (size_t n = 0; n < x.size(); n++) {
        txInterp_put(&t, x[n]);
        for (unsigned p = 0; p < 6; p++) {
            size_t m = 6 * n + p;
            double ref = 0;
            for (size_t k = 0; k < h.size() && k <= m; k++)
                if ((m - k) % 6 == 0)
                    ref += h[k] * x[(m - k) / 6];
            worst = std::max(worst, abs(txInterp_out(&t, p) - (int)lrint(ref)));
        }
    }
    REQUIRE(worst <= 2);
}
