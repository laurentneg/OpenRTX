/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <stdint.h>

extern "C" {
#include "core/spectrum.h"
}

TEST_CASE("Spectrum bin frequency is centred", "[spectrum]")
{
    freq_t center = 430000000;
    freq_t step = 12500;
    uint8_t n = 63;

    REQUIRE(spectrum_bin_freq(center, step, n, 31) == center);
    REQUIRE(spectrum_bin_freq(center, step, n, 30) == center - step);
    REQUIRE(spectrum_bin_freq(center, step, n, 32) == center + step);
    REQUIRE(spectrum_bin_freq(center, step, n, 0) ==
            center - (freq_t)31 * step);
    REQUIRE(spectrum_bin_freq(center, step, n, 62) ==
            center + (freq_t)31 * step);
}

TEST_CASE("Spectrum columns follow the 8.33 kHz channels", "[spectrum]")
{
    REQUIRE(spectrum_bin_freq(125000000, 8333, 63, 32) == 125008333);
    REQUIRE(spectrum_bin_freq(125000000, 8333, 63, 33) == 125016667);
    REQUIRE(spectrum_bin_freq(125000000, 8333, 63, 34) == 125025000);
    REQUIRE(spectrum_bin_freq(125000000, 8333, 63, 1) == 124750000);
}

TEST_CASE("Spectrum frequency stays in band limits", "[spectrum]")
{
    REQUIRE(spectrum_freq_in_limits(145000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(430000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(136000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(174000000, true, 136, 174,
                                    true, 400, 480) == true);
    REQUIRE(spectrum_freq_in_limits(100000000, true, 136, 174,
                                    true, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(300000000, true, 136, 174,
                                    true, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(145000000, false, 136, 174,
                                    false, 400, 480) == false);
    REQUIRE(spectrum_freq_in_limits(0, true, 136, 174,
                                    true, 400, 480) == false);
}

TEST_CASE("Spectrum column counts", "[spectrum]")
{
    REQUIRE(spectrum_bins_valid(19));
    REQUIRE(spectrum_bins_valid(39));
    REQUIRE(spectrum_bins_valid(79));
    REQUIRE(spectrum_bins_valid(0) == false);
    REQUIRE(spectrum_bins_valid(63) == false);
    REQUIRE(spectrum_bins_valid(80) == false);
    REQUIRE(spectrum_bins_valid(255) == false);

    /* Garbage from an older settings image falls back to the default. */
    REQUIRE(spectrum_bins_sanitize(0) == SPECTRUM_BINS_DEFAULT);
    REQUIRE(spectrum_bins_sanitize(0xff) == SPECTRUM_BINS_DEFAULT);
    REQUIRE(spectrum_bins_sanitize(39) == 39);

    REQUIRE(spectrum_bins_next(19, true) == 39);
    REQUIRE(spectrum_bins_next(39, true) == 79);
    REQUIRE(spectrum_bins_next(19, false) ==
            (spectrum_bins_valid(159) ? 159 : 79));
    REQUIRE(spectrum_bins_next(79, false) == 39);
    if (spectrum_bins_valid(159))
    {
        REQUIRE(spectrum_bins_next(79, true) == 159);
        REQUIRE(spectrum_bins_next(159, true) == 19);
    }
    else
    {
        REQUIRE(spectrum_bins_next(79, true) == 19);
    }
}

TEST_CASE("Spectrum column count can change", "[spectrum]")
{
    int16_t live[SPECTRUM_BINS_MAX];

    spectrum_start(430000000, 12500, 0);
    REQUIRE(spectrum_bin_count() == SPECTRUM_BINS_DEFAULT);
    spectrum_set_bins(19);
    REQUIRE(spectrum_bin_count() == 19);
    REQUIRE(spectrum_get_center() == 430000000);
    REQUIRE(spectrum_get_step() == 12500);
    spectrum_copy(live, NULL, 19);
    for (int i = 0; i < 19; i++)
        REQUIRE(live[i] == SPECTRUM_FLOOR_DBM);
    spectrum_set_bins(64);
    REQUIRE(spectrum_bin_count() == SPECTRUM_BINS_DEFAULT);
    spectrum_stop();
}

TEST_CASE("Spectrum listen mode of a channel", "[spectrum][sql]")
{
    REQUIRE(spectrum_listen_of(OPMODE_FM, true) == OPMODE_FM);
    REQUIRE(spectrum_listen_of(OPMODE_AM, true) == OPMODE_AM);
    REQUIRE(spectrum_listen_of(OPMODE_USB, false) == OPMODE_USB);
    REQUIRE(spectrum_listen_of(OPMODE_LSB, false) == OPMODE_LSB);
    REQUIRE(spectrum_listen_of(OPMODE_TETRA, false) == OPMODE_FM);
    REQUIRE(spectrum_listen_of(OPMODE_NONE, false) == OPMODE_FM);
    /* VFO spectrum: the receiver has the channel's own settings. */
    REQUIRE(spectrum_listen_of(OPMODE_DMR, false) == OPMODE_DMR);
    REQUIRE(spectrum_listen_of(OPMODE_DSTAR, false) == OPMODE_DSTAR);
    REQUIRE(spectrum_listen_of(OPMODE_P25, true) == OPMODE_P25);
#ifdef CONFIG_DVAUTO
    REQUIRE(spectrum_listen_of(OPMODE_DMR, true) == OPMODE_AUTO);
    REQUIRE(spectrum_listen_of(OPMODE_YSF, true) == OPMODE_AUTO);
#else
    REQUIRE(spectrum_listen_of(OPMODE_DMR, true) == OPMODE_DMR);
#endif
}

/* Sweep until the squelch bar holds a column, at most a few sweeps. */
static bool sweep_until_hold(rtxStatus_t *st)
{
    for (int i = 0; i < 400 && !spectrum_is_hold(); i++)
        spectrum_hop(st);
    return spectrum_is_hold();
}

TEST_CASE("Spectrum squelch bar holds and resumes", "[spectrum][sql]")
{
    rtxStatus_t st = {};
    freq_t center = 433500000;
    long long t = 1000000;

    spectrum_start(center, 12500, 19);
    REQUIRE(spectrum_get_sql() == 0);

    /* No bar: the sweep never stops on its own. */
    for (int i = 0; i < 10; i++)
        spectrum_hop(&st);
    REQUIRE_FALSE(spectrum_is_hold());

    /* A bar under everything: the first column measured is held. */
    spectrum_set_sql(SPECTRUM_FLOOR_DBM + 1);
    REQUIRE(spectrum_get_sql() == SPECTRUM_FLOOR_DBM + 1);
    REQUIRE(sweep_until_hold(&st));
    REQUIRE(spectrum_is_auto_hold());
    uint8_t held = spectrum_hold_index();
    REQUIRE(held < 19);

    /* The receiver is parked on that column, in the listen mode. */
    spectrum_set_listen_mode(OPMODE_AM);
    spectrum_park(&st);
    REQUIRE(st.rxFrequency == spectrum_bin_freq(center, 12500, 19, held));
    REQUIRE(st.opMode == OPMODE_AM);
    REQUIRE(spectrum_rx_mode() == OPMODE_AM);

    /* Never seen once tuned: a false peak, released after the window. */
    REQUIRE_FALSE(spectrum_hold_check(-140, t));
    REQUIRE_FALSE(spectrum_hold_check(-140, t + SPECTRUM_SQL_CONFIRM_MS - 1));
    REQUIRE(spectrum_hold_check(-140, t + SPECTRUM_SQL_CONFIRM_MS));
    REQUIRE_FALSE(spectrum_is_hold());
    REQUIRE(spectrum_rx_mode() == OPMODE_FM);

    /* A call: held while heard, released SPECTRUM_SQL_HANG_MS after. */
    REQUIRE(sweep_until_hold(&st));
    spectrum_park(&st);
    t += 10000;
    REQUIRE_FALSE(spectrum_hold_check(-100, t));
    for (int k = 1; k <= 20; k++)
        REQUIRE_FALSE(spectrum_hold_check(-100, t + k * 500));
    t += 20 * 500;
    /* Just under the bar but within the hysteresis: still the call. */
    REQUIRE_FALSE(spectrum_hold_check(SPECTRUM_FLOOR_DBM + 1 -
                                      SPECTRUM_SQL_HYST_DB, t + 100));
    t += 100;
    REQUIRE_FALSE(spectrum_hold_check(-150, t + SPECTRUM_SQL_HANG_MS - 1));
    REQUIRE(spectrum_hold_check(-150, t + SPECTRUM_SQL_HANG_MS));
    REQUIRE_FALSE(spectrum_is_hold());

    /* Released by hand (#): the sweep goes on, that column is skipped. */
    REQUIRE(sweep_until_hold(&st));
    held = spectrum_hold_index();
    spectrum_set_hold(false);
    REQUIRE_FALSE(spectrum_is_hold());
    for (int i = 0; i < 18; i++)
        spectrum_hop(&st);
    if (spectrum_is_hold())
        REQUIRE(spectrum_hold_index() != held);

    /* A hold by hand listens to the centre and ignores the bar's end. */
    spectrum_set_sql(0);
    spectrum_set_hold(true);
    REQUIRE(spectrum_is_hold());
    REQUIRE_FALSE(spectrum_is_auto_hold());
    REQUIRE(spectrum_hold_index() == 19 / 2);
    REQUIRE_FALSE(spectrum_hold_check(-150, t + 100000));
    REQUIRE(spectrum_is_hold());
    spectrum_set_hold(false);

    /* Moving the centre ends an auto hold. */
    spectrum_set_sql(SPECTRUM_FLOOR_DBM + 1);
    REQUIRE(sweep_until_hold(&st));
    spectrum_set_center(center + 12500);
    REQUIRE_FALSE(spectrum_is_hold());

    /* A new start (scan, roaming probe) has no bar. */
    spectrum_start(center, 12500, 19);
    REQUIRE(spectrum_get_sql() == 0);
    spectrum_stop();
}

TEST_CASE("Spectrum squelch bar on a list of channels", "[spectrum][sql]")
{
    rtxStatus_t st = {};
    freq_t cols[5] = { 145500000, 0, 433500000, 446006250, 145600000 };
    uint8_t modes[5] = { OPMODE_AM, OPMODE_FM, OPMODE_FM, OPMODE_USB,
                         OPMODE_TETRA };

    spectrum_start_list(cols, 5);
    spectrum_set_list_modes(modes, 5);
    spectrum_set_sql(SPECTRUM_FLOOR_DBM + 1);
    REQUIRE(sweep_until_hold(&st));
    uint8_t held = spectrum_hold_index();

    REQUIRE(cols[held] != 0);
    spectrum_park(&st);
    REQUIRE(st.rxFrequency == cols[held]);
    REQUIRE(st.opMode == spectrum_listen_of(modes[held], true));
    spectrum_stop();
    REQUIRE(spectrum_get_sql() == 0);
}
