/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The close call search (core/close_call.c) on the radio's sweep
 * (core/spectrum.c), against a simulated receiver with a 25 kHz filter and
 * a frequency counter that knows only the strongest carrier.
 */

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <vector>

extern "C" {
#include "core/close_call.h"
#include "core/spectrum.h"
#include "core/state.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"

state_t state;
const freq_t freq_steps[] = { 6250, 12500, 25000 };
const size_t n_freq_steps = 3;
}

static double nowUs;
static rtxStatus_t st;
static std::map<freq_t, int> carriers;
static bool hasCounter, counting, countUhf;
static double countEnd;
static int fullTunes, starts, stops;

static int levelOn(freq_t f)
{
    int best = -117;

    for (auto &c : carriers)
    {
        int64_t d = std::abs((int64_t)c.first - (int64_t)f);
        int v = c.second;

        if (d > 11000)
            v -= 45 + (int)(d / 10000);
        if (v > best)
            best = v;
    }
    return best;
}

extern "C" {
void delayUs(unsigned int us) { nowUs += us; }
void delayMs(unsigned int ms) { nowUs += ms * 1000.0; }
long long getTick() { return (long long)(nowUs / 1000); }

rssi_t radio_getRssi()
{
    /* The counter must be off whenever a level is read */
    REQUIRE_FALSE(counting);
    nowUs += 20;
    return levelOn(st.rxFrequency);
}

void radio_enableRx()
{
    REQUIRE_FALSE(counting);
    nowUs += 5000;
    fullTunes++;
}

bool radio_tuneRxFast(void) { return true; }
void radio_disableAfOutput() { }

bool radio_freqCounterStart(bool uhf)
{
    if (!hasCounter)
        return false;
    counting = true;
    countUhf = uhf;
    countEnd = nowUs + 200000;
    starts++;
    return true;
}

bool radio_freqCounterRead(freq_t *freq)
{
    int best = -60;     /* deaf to anything weaker */

    if (nowUs < countEnd)
        return false;
    *freq = 123456780;  /* noise */
    for (auto &c : carriers)
    {
        if ((c.first >= 300000000) == countUhf && c.second > best)
        {
            best = c.second;
            *freq = c.first + 430;
        }
    }
    return true;
}

void radio_freqCounterStop(void)
{
    counting = false;
    stops++;
}

const hwInfo_t *platform_getHwInfo()
{
    static hwInfo_t hw;

    return &hw;
}
}

static void begin(bool counter, ccBand_t band)
{
    close_call_stop();
    close_call_release();
    carriers.clear();
    hasCounter = counter;
    starts = stops = fullTunes = 0;
    st = {};
    st.bandwidth = BW_12_5;
    close_call_start(band);
}

/* The RTX thread, until something is heard or the time is up. */
static freq_t run(double seconds)
{
    double end = nowUs + seconds * 1e6;
    ccView_t v;

    while (nowUs < end && close_call_is_searching())
        close_call_hop(&st);
    close_call_view(&v);
    return v.heard;
}

TEST_CASE("Usual channels of a measured frequency", "[closecall]")
{
    REQUIRE(cc_snap(145500430) == 145500000);
    REQUIRE(cc_snap(433512100) == 433512500);
    REQUIRE(cc_snap(446006100) == 446006250);
    REQUIRE(cc_snap(145010200) == 145010000);
    REQUIRE(cc_snap(0) == 0);
}

TEST_CASE("Captures are kept by strength", "[closecall]")
{
    ccList_t l = {};

    REQUIRE(cc_list_add(&l, 145000000, -80));
    REQUIRE(cc_list_add(&l, 433000000, -50));
    REQUIRE(cc_list_add(&l, 446006250, -65));
    REQUIRE(l.n == 3);
    REQUIRE(l.hit[0].freq == 433000000);
    REQUIRE(l.hit[1].freq == 446006250);
    REQUIRE(l.hit[2].freq == 145000000);

    /* A new level moves it */
    REQUIRE(cc_list_add(&l, 145000000, -40));
    REQUIRE(l.n == 3);
    REQUIRE(l.hit[0].freq == 145000000);

    /* A neighbour channel is the same signal, the stronger one stays */
    REQUIRE_FALSE(cc_list_add(&l, 145012500, -45));
    REQUIRE(cc_list_add(&l, 145012500, -30));
    REQUIRE(l.n == 3);
    REQUIRE(l.hit[0].freq == 145012500);

    /* Splatter, before or after its transmitter */
    REQUIRE_FALSE(cc_list_add(&l, 145062500, -75));
    REQUIRE(cc_list_add(&l, 150050000, -90));
    REQUIRE(cc_list_add(&l, 150000000, -45));
    REQUIRE(cc_list_find(&l, 150050000) == -1);

    cc_list_remove(&l, 150000000);
    REQUIRE(cc_list_find(&l, 150000000) == -1);
    REQUIRE(l.n == 3);
}

TEST_CASE("A full list loses its weakest capture", "[closecall]")
{
    ccList_t l = {};

    for (int i = 0; i < CC_HITS_MAX; i++)
        REQUIRE(cc_list_add(&l, 140000000 + i * 1000000, -60 - i));
    REQUIRE_FALSE(cc_list_add(&l, 160000000, -100));
    REQUIRE(cc_list_add(&l, 160000000, -50));
    REQUIRE(l.n == CC_HITS_MAX);
    REQUIRE(l.hit[0].freq == 160000000);
    REQUIRE(cc_list_find(&l, 140000000 + (CC_HITS_MAX - 1) * 1000000) == -1);
}

TEST_CASE("The counter finds a near transmitter at once", "[closecall]")
{
    begin(true, CC_BAND_ALL);
    carriers[446006250] = -40;

    double t0 = nowUs;
    REQUIRE(run(10) == 446006250);
    REQUIRE((nowUs - t0) / 1e6 < 3.5);
    REQUIRE_FALSE(counting);
    REQUIRE(spectrum_is_hold());
    REQUIRE(spectrum_get_center() == 446006250);
}

TEST_CASE("The stronger of two bands is heard first", "[closecall]")
{
    ccView_t v;

    begin(true, CC_BAND_ALL);
    carriers[145500000] = -55;
    carriers[433500000] = -45;
    REQUIRE(run(10) == 433500000);
    close_call_view(&v);
    REQUIRE(v.list.n == 2);
    REQUIRE(v.list.hit[0].freq == 433500000);
    REQUIRE(v.list.hit[1].freq == 145500000);

    /* Another one: the second, and the first does not come back */
    close_call_next();
    REQUIRE(run(10) == 145500000);
    close_call_next();
    REQUIRE(run(20) == 0);
    close_call_view(&v);
    REQUIRE(v.list.n == 0);
}

TEST_CASE("The user listens to a capture of the list", "[closecall]")
{
    begin(true, CC_BAND_ALL);
    carriers[145500000] = -55;
    carriers[433500000] = -45;
    run(10);
    close_call_listen(145500000);
    REQUIRE_FALSE(spectrum_is_hold());
    REQUIRE(run(1) == 145500000);
    REQUIRE(spectrum_get_center() == 145500000);
}

TEST_CASE("Without a counter the sweep finds it", "[closecall]")
{
    for (freq_t f : { 136000000u, 145512500u, 146006250u, 173990000u,
                      174000000u })
    {
        CAPTURE(f);
        begin(false, CC_BAND_VHF);
        carriers[f] = -60;
        REQUIRE(run(40) == f);
        REQUIRE(starts == 0);
    }
}

TEST_CASE("Only the chosen band is searched", "[closecall]")
{
    begin(true, CC_BAND_VHF);
    carriers[433500000] = -30;
    REQUIRE(run(30) == 0);
    close_call_set_band(CC_BAND_UHF);
    REQUIRE(run(10) == 433500000);
}

TEST_CASE("Noise is never a capture", "[closecall]")
{
    ccView_t v;

    begin(true, CC_BAND_ALL);
    carriers[145500000] = -105;
    REQUIRE(run(90) == 0);
    close_call_view(&v);
    REQUIRE(v.list.n == 0);
    REQUIRE(starts - stops <= 1);
}

TEST_CASE("Stopping gives the counter up", "[closecall]")
{
    begin(true, CC_BAND_ALL);
    close_call_hop(&st);
    REQUIRE(counting);
    close_call_stop();
    REQUIRE_FALSE(close_call_is_searching());
    /* What the RTX thread does on its next turn */
    close_call_release();
    REQUIRE_FALSE(counting);
    REQUIRE_FALSE(spectrum_is_active());
}
