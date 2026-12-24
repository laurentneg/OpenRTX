/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The radio's sweep (core/spectrum.c) against a simulated BK4819. The RSSI
 * lags as measured on the C62 (console of 20/12/2026): after a restart of
 * the receiver it climbs from -160 dBm, 12 dB under the noise at 5 ms and
 * 3 dB at 10 ms; after a fast retune it keeps the old level a little, then
 * moves to the new one.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <map>
#include <vector>

extern "C" {
#include "core/spectrum.h"
#include "core/state.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"

state_t state;
const freq_t freq_steps[] = { 6250, 12500, 25000 };
const size_t n_freq_steps = 3;
}

static const double NOISE = -116.5;
static const double TAU_US = 3900;
static const double HOLD_US = 1000;

static double nowUs;
static double level, target, movedAt;
static bool running;
static int restarts;
static rtxStatus_t st;
static std::map<freq_t, double> carriers;
static uint8_t tunedWidth;

static double levelNow()
{
    double t = nowUs - movedAt;

    return (t <= 0) ? level : target + (level - target) * exp(-t / TAU_US);
}

static void tune(double from, double delay)
{
    auto c = carriers.find(st.rxFrequency);

    level = from;
    target = (c == carriers.end()) ? NOISE : c->second;
    movedAt = nowUs + delay;
}

extern "C" {
void delayUs(unsigned int us) { nowUs += us; }
void delayMs(unsigned int ms) { nowUs += ms * 1000.0; }
long long getTick() { return (long long)(nowUs / 1000); }

rssi_t radio_getRssi()
{
    nowUs += 20;
    return (rssi_t)floor(levelNow());
}

void radio_enableRx()
{
    nowUs += 5000;
    running = true;
    tunedWidth = st.bandwidth;
    restarts++;
    tune(-160, 0);
}

bool radio_tuneRxFast(void)
{
    if (!running)
        return false;
    tune(levelNow(), HOLD_US);
    return true;
}

void radio_disableAfOutput() { }

const hwInfo_t *platform_getHwInfo()
{
    static hwInfo_t hw;

    hw.vhf_band = 1;
    hw.vhf_minFreq = 136;
    hw.vhf_maxFreq = 174;
    hw.uhf_band = 1;
    hw.uhf_minFreq = 400;
    hw.uhf_maxFreq = 480;
    return &hw;
}
}

static const freq_t STEP = 12500;
static const uint8_t N = 39;

static void reset()
{
    spectrum_stop();
    carriers.clear();
    running = false;
    restarts = 0;
    st = {};
    st.bandwidth = BW_12_5;
}

static std::vector<int16_t> sweep()
{
    std::vector<int16_t> v(spectrum_bin_count());
    uint32_t s = spectrum_sweeps();

    while (spectrum_sweeps() < s + 1)
        spectrum_hop(&st);
    spectrum_copy(v.data(), NULL, (uint8_t)v.size());
    return v;
}

TEST_CASE("A frequency reads the same in every column", "[spectrum][sweep]")
{
    const freq_t f = 145500000;

    for (double dbm : { -108.0, -80.0, -50.0 })
    {
        reset();
        carriers[f] = dbm;
        for (int at : { 0, 1, 2, N / 2 - 1, N / 2, N / 2 + 1, N - 1 })
        {
            spectrum_start(f - (at - N / 2) * STEP, STEP, N);
            for (int pass = 0; pass < 2; pass++)
            {
                std::vector<int16_t> v = sweep();

                CAPTURE(dbm, at, pass);
                REQUIRE(std::abs(v[at] - dbm) <= 3);
            }
        }
    }
}

TEST_CASE("Noise reads the same in every column", "[spectrum][sweep]")
{
    reset();
    spectrum_start(145500000, STEP, N);
    for (int pass = 0; pass < 3; pass++)
    {
        std::vector<int16_t> v = sweep();

        for (int i = 0; i < N; i++)
        {
            CAPTURE(pass, i, v[i]);
            REQUIRE(std::abs(v[i] - NOISE) <= 3);
        }
        /* A move of the centre in the middle of a sweep */
        for (int i = 0; i < 2; i++)
            spectrum_hop(&st);
        spectrum_set_center(145500000 + (pass + 1) * STEP);
    }
}

TEST_CASE("A strong signal leaves no tail on the next column",
          "[spectrum][sweep]")
{
    reset();
    carriers[145500000] = -50;
    spectrum_start(145500000, STEP, N);
    sweep();
    std::vector<int16_t> v = sweep();

    REQUIRE(std::abs(v[N / 2] + 50) <= 3);
    REQUIRE(v[N / 2 + 1] <= NOISE + 4);
    REQUIRE(v[N / 2 + 2] <= NOISE + 4);
}

TEST_CASE("Listening to the centre shows the level of the sweep",
          "[spectrum][sweep]")
{
    reset();
    carriers[145500000] = -90;
    spectrum_start(145500000, STEP, N);
    int16_t swept = sweep()[N / 2];
    int16_t live[N];

    spectrum_set_hold(true);
    /* Not parked yet: the level of another frequency is not shown */
    spectrum_hold_sample(-40);
    spectrum_copy(live, NULL, N);
    REQUIRE(live[N / 2] == swept);

    REQUIRE(spectrum_park(&st));
    REQUIRE_FALSE(spectrum_park(&st));
    REQUIRE(st.rxFrequency == 145500000);
    spectrum_hold_sample(radio_getRssi());
    spectrum_copy(live, NULL, N);
    REQUIRE(std::abs(live[N / 2] - swept) <= 3);
}

TEST_CASE("A busy channel is found wherever it is in the batch",
          "[spectrum][scan]")
{
    /* The scan: batches of 16 one after the other, the same for a list
     * of 16 channels, against a threshold 5 dB under the signal */
    freq_t list[16];

    for (int busy = 0; busy < 16; busy++)
    {
        reset();
        for (int i = 0; i < 16; i++)
            list[i] = 446006250 + i * 12500;
        carriers[list[busy]] = -100;
        for (int pass = 0; pass < 3; pass++)
        {
            spectrum_start_list(list, 16);
            std::vector<int16_t> v = sweep();

            CAPTURE(busy, pass, v[busy]);
            REQUIRE(v[busy] > -105);
            for (int i = 0; i < 16; i++)
                if (i != busy)
                    REQUIRE(v[i] <= -105);
        }
        /* Another frequency taken by the radio in between */
        spectrum_rx_restarted(true);
        tune(-160, 0);
        spectrum_start_list(list, 16);
        REQUIRE(sweep()[busy] > -105);
    }
}

TEST_CASE("The receiver is not restarted at every batch",
          "[spectrum][scan]")
{
    freq_t list[16];

    reset();
    for (int i = 0; i < 16; i++)
        list[i] = 446006250 + i * 12500;
    spectrum_start_list(list, 16);
    sweep();
    double t0 = nowUs;
    for (int b = 0; b < 10; b++)
    {
        spectrum_start_list(list, 16);
        sweep();
    }
    REQUIRE(restarts == 1);
    /* 3.5 ms a channel and 10 ms at the start of a batch before */
    REQUIRE((nowUs - t0) / 10 < 65000);
}

TEST_CASE("Memory channels are probed at 12.5 kHz from a 6.25 kHz one",
          "[spectrum][scan]")
{
    freq_t list[4] = { 145500000, 145512500, 145525000, 145537500 };

    reset();
    st.bandwidth = BW_6_25;
    spectrum_start_list(list, 4);
    sweep();
    REQUIRE(tunedWidth == BW_6_25);         /* a VFO scan: as it listens */
    spectrum_start_list(list, 4);
    spectrum_set_list_wide(true);
    sweep();
    REQUIRE(tunedWidth == BW_12_5);
    spectrum_set_hold(true);
    REQUIRE(spectrum_park(&st));
    REQUIRE(tunedWidth == BW_6_25);         /* listening: the channel's */
}

TEST_CASE("Levels slide with the centre", "[spectrum]")
{
    int16_t v[5] = { 1, 2, 3, 4, 5 };

    spectrum_slide(v, 5, 2, 0);
    REQUIRE((v[0] == 3 && v[2] == 5 && v[3] == 0 && v[4] == 0));
    spectrum_slide(v, 5, -1, 9);
    REQUIRE((v[0] == 9 && v[1] == 3 && v[4] == 0));
    spectrum_slide(v, 5, 5, 7);
    REQUIRE((v[0] == 7 && v[4] == 7));
}
