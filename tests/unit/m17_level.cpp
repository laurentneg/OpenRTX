/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Voice level of M17 (core/m17_level.c): quiet and loud voices leave at the
 * same level and are played at the same level, Mic Gain Dig still counts.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

extern "C" {
#include "core/m17_level.h"
#include "core/mic_gain.h"
}

static const size_t FRAME = MIC_NOISE_FRAME;

/* Ten seconds: 600 ms words, 400 ms pauses with a little noise */
static std::vector<int16_t> voice(double peak)
{
    std::vector<int16_t> x(500 * FRAME);

    std::srand(1);
    for (size_t i = 0; i < x.size(); i++) {
        double v = (std::rand() / (double) RAND_MAX - 0.5) * peak / 50;

        if ((i / FRAME) % 50 < 30)
            v += peak * std::sin(2 * M_PI * 200 * i / 8000.0);
        x[i] = (int16_t) std::lround(v);
    }
    return x;
}

/* Highest peak of the last three seconds, dBFS */
static double peak_db(const std::vector<int16_t> &x)
{
    int p = 1;

    for (size_t i = 350 * FRAME; i < x.size(); i++)
        p = std::max(p, std::abs((int) x[i]));
    return 20 * std::log10(p / 32767.0);
}

static double sent(double peak, int8_t gain_db)
{
    m17TxLevel_t st;
    std::vector<int16_t> x = voice(peak);

    mic_gain_dig_set_db(gain_db);
    m17_txLevel_init(&st, 13);
    mic_noise_begin(&st.noise);
    for (size_t i = 0; i < x.size(); i += FRAME)
        m17_txLevel(&st, &x[i]);
    mic_gain_dig_set_db(0);
    return peak_db(x);
}

TEST_CASE("M17 sends quiet and loud voices at one level", "[m17][level]")
{
    for (double peak : { 500.0, 1000.0, 3000.0, 12000.0 }) {
        double db = sent(peak, 0);

        INFO("microphone peak " << peak << ": " << db << " dBFS");
        REQUIRE(db > -4.0);
        REQUIRE(db < -1.5);
    }
    /* Four times the old fixed gain at most */
    REQUIRE(sent(100, 0) < -14.0);
}

TEST_CASE("M17 microphone gain changes what is sent", "[m17][level]")
{
    double at0 = sent(1000, 0);

    REQUIRE(std::fabs(sent(1000, -9) - (at0 - 9)) < 0.5);
    REQUIRE(sent(1000, 6) > at0 + 1.0);
}

TEST_CASE("M17 plays quiet and loud stations at one level", "[m17][level]")
{
    for (double peak : { 1000.0, 4000.0, 30000.0 }) {
        micAgc_t agc;
        std::vector<int16_t> x = voice(peak);

        m17_rxLevel_init(&agc);
        for (size_t i = 0; i < x.size(); i += FRAME)
            m17_rxLevel(&agc, &x[i], FRAME);

        double db = peak_db(x);

        INFO("decoded peak " << peak << ": " << db << " dBFS");
        REQUIRE(db > -11.5);
        REQUIRE(db < -9.5);
    }
}
