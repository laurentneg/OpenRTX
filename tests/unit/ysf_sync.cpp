/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * C4FM receiver taking its timing and levels from each frame sync
 * (ysf_demod_aid_init), fed as dv_link does: frames read on a transmitter
 * whose clock and frequency are off, in noise. Without the sync the timing
 * loop slipped on such signals and most frames were lost.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

extern "C" {
#include "protocols/YSF/ysf.h"
#include "protocols/YSF/ysf_modem.h"
}

static const int FRAMES = 60;

/* Silence, then frames of random voice, root-raised cosine */
static std::vector<double> transmission(void)
{
    ysf_mod m;
    std::vector<double> x;
    int16_t out[16];

    std::srand(5);
    ysf_mod_init(&m, 4 * 256);
    ysf_mod_set_pulse(&m, YSF_PULSE_RRC);
    x.assign(1237, 0.0);
    for (int n = 0; n < FRAMES; n++) {
        ysf_fich f;
        uint8_t dch[20], frame[YSF_FRAME_BYTES], d[YSF_FRAME_DIBITS];

        std::memset(&f, 0, sizeof(f));
        std::memset(dch, 'A', sizeof(dch));
        f.fi = n ? YSF_FI_COMMUNICATION : YSF_FI_HEADER;
        f.dt = YSF_DT_VD_MODE2;
        f.ft = 7;
        f.fn = (uint8_t) (n % 8);
        ysf_frame_build(&f, dch, NULL, frame);
        for (size_t i = YSF_SYNC_BYTES + YSF_FICH_BYTES; n && i < sizeof(frame);
             i++)
            frame[i] = (uint8_t) (std::rand() >> 7);
        ysf_bytes_to_dibits(frame, YSF_FRAME_BYTES, d);
        for (uint8_t v : d) {
            size_t k = ysf_mod_dibit(&m, v, out);

            x.insert(x.end(), out, out + k);
        }
    }
    size_t k = ysf_mod_flush(&m, out);
    x.insert(x.end(), out, out + k);
    x.insert(x.end(), 400, 0.0);
    return x;
}

/* Frames whose FICH reads right */
static int receive(const std::vector<double> &tx, double ppm, double offset,
                   double noise, int sign, bool aid)
{
    static ysf_demod d;
    std::mt19937 rng(7);
    std::normal_distribution<double> gauss(0, noise);
    std::vector<uint8_t> db;
    std::vector<int16_t> y;
    unsigned quiet = 0;
    int ok = 0;

    for (double t = 16; t < tx.size() - 16; t += 1 + ppm * 1e-6) {
        long i0 = (long) t;
        double v = 0;

        for (long i = i0 - 12; i <= i0 + 12; i++) {
            double u = t - i;
            double w = 0.5 + 0.5 * std::cos(M_PI * u / 13.5);

            v += tx[i] * w * (u == 0 ? 1 : std::sin(M_PI * u) / (M_PI * u));
        }
        y.push_back((int16_t) std::lround(sign * (v + offset) + gauss(rng)));
    }

    ysf_demod_init(&d);
    d.onset_reacquire = true;
    if (aid)
        ysf_demod_aid_init(&d);
    for (size_t s = 0; s + 160 <= y.size(); s += 160) {
        uint8_t got[256];

        if (aid && quiet > YSF_FRAME_DIBITS)
            d.sync_free = true;
        size_t n = ysf_demod_samples(&d, &y[s], 160, got, sizeof(got));

        db.resize(db.size() - std::min<size_t>(db.size(), d.sync_redo));
        for (size_t i = 0; i < n; i++)
            db.push_back(sign < 0 ? got[i] ^ 2 : got[i]);
        quiet += (unsigned) n;
        while (db.size() >= YSF_FRAME_DIBITS) {
            size_t at = ysf_find_sync(db.data(), db.size(),
                                      YSF_SYNC_MAX_ERRORS);
            uint8_t frame[YSF_FRAME_BYTES];
            ysf_fich f;

            if (at == (size_t) -1) {
                db.erase(db.begin(), db.end() - 40);
                break;
            }
            db.erase(db.begin(), db.begin() + at);
            if (db.size() < YSF_FRAME_DIBITS)
                break;
            ysf_dibits_to_bytes(db.data(), YSF_FRAME_DIBITS, frame);
            if (!ysf_fich_decode(frame + YSF_SYNC_BYTES, &f)) {
                db.erase(db.begin());
                continue;
            }
            db.erase(db.begin(), db.begin() + YSF_FRAME_DIBITS);
            ok++;
            quiet = 0;
            d.onset_reacquire = false;
        }
    }
    return ok;
}

TEST_CASE("C4FM frames read with the transmitter's clock off", "[ysf][sync]")
{
    std::vector<double> tx = transmission();

    /* Outer symbols are at 10800 */
    for (double ppm : { 0.0, 100.0, -100.0, 200.0, -200.0, 300.0 }) {
        INFO("clock " << ppm << " ppm");
        REQUIRE(receive(tx, ppm, 0, 600, 1, true) == FRAMES);
    }
    /* What it was: kept to see the test bites */
    REQUIRE(receive(tx, 200, 0, 600, 1, false) < FRAMES / 2);
}

TEST_CASE("C4FM frames read off frequency and inverted", "[ysf][sync]")
{
    std::vector<double> tx = transmission();

    for (double offset : { 1500.0, -1500.0 }) {
        INFO("offset " << offset);
        REQUIRE(receive(tx, 50, offset, 600, 1, true) == FRAMES);
        REQUIRE(receive(tx, 50, offset, 600, -1, true) == FRAMES);
    }
}

TEST_CASE("C4FM sync not found in noise", "[ysf][sync]")
{
    std::vector<double> quiet(80000, 0.0);

    REQUIRE(receive(quiet, 0, 0, 6000, 1, true) == 0);
}
