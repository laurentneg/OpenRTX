/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Auto mode finding DMR with dv_link's 8 kHz receiver, on what a DMR
 * station really sends: both timeslots of a 60 ms frame. A repeater
 * fills the slot without a call with idle bursts, each with a data sync;
 * an MMDVM hotspot (and the C62 itself) fills it with its idle burst.
 * The call's slot has a sync only once in six bursts (burst A of each
 * voice superframe), so the receiver finds the idle slot first most of
 * the time.
 */

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <random>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "protocols/DMR/dmr.h"
#include "protocols/P25/P25Tx.h"
#include "protocols/YSF/ysf.h"
#include "protocols/YSF/ysf_modem.h"
#include "rtx/dv_auto.h"
#include "rtx/dv_link.h"
#include "rtx/rtx.h"
}

/* What dv_link needs from the platform: a clock that follows the samples */
static long long fake_ms;

extern "C" long long getTick()
{
    return fake_ms;
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

/* A strong carrier: the Auto mode's FM squelch is open */
extern "C" rssi_t rtx_getRssi()
{
    return -60;
}

namespace {

/* MMDVM_HS's idle burst, as the C62 sends it in the slot it does not use */
const uint8_t hs_fill[39] = {
    0x63, 0xEA, 0x00, 0x76, 0x6C, 0x76, 0xC4, 0x52, 0xC8, 0x78,
    0x09, 0x2D, 0xB8, 0x79, 0x27, 0x57, 0x9B, 0x31, 0xBC, 0x3E,
    0xEA, 0x45, 0xC3, 0x30, 0x49, 0x17, 0x93, 0xAE, 0x8B, 0x6D,
    0xA4, 0xA5, 0xAD, 0xA2, 0xF1, 0x35, 0xB5, 0x3C, 0x1E
};

const uint8_t CC = 1;

/*
 * 8 kHz samples brought to the 48 kHz of the discriminator, which Auto
 * looks for P25 in: a windowed sin(x)/x over +-8 samples, each sixth
 * output the sample itself.
 */
std::vector<int16_t> to48k(const std::vector<int16_t> &x)
{
    const int SPAN = 8;
    static std::vector<double> h;
    std::vector<int16_t> y(x.size() * 6);

    if (h.empty())
        for (int i = -SPAN * 6; i <= SPAN * 6; i++) {
            double t = M_PI * i / 6.0;
            double w = 0.5 + 0.5 * cos(M_PI * i / (SPAN * 6.0));

            h.push_back(i == 0 ? 1.0 : w * sin(t) / t);
        }
    for (size_t n = 0; n < y.size(); n++) {
        long at = (long) (n / 6);
        double v = 0;

        for (long k = at - SPAN + 1; k <= at + SPAN; k++) {
            long i = (long) n - 6 * k + SPAN * 6;

            if (k >= 0 && k < (long) x.size() && i >= 0 &&
                i < (long) h.size())
                v += x[(size_t) k] * h[(size_t) i];
        }
        y[n] = (int16_t) std::lround(std::max(-32767.0,
                                              std::min(32767.0, v)));
    }
    return y;
}

/* 20 ms into Auto as dv_io does: 48 kHz for P25, one in six for the rest */
void auto_feed(const int16_t *wide, rtxStatus_t *st)
{
    int16_t x[160];

    for (size_t i = 0; i < 160; i++)
        x[i] = wide[6 * i];
    fake_ms += 20;
    dv_link_auto_p25(wide, 960);
    dv_link_rx(x, 160, st);
}

struct Station {
    ysf_mod m;
    std::vector<int16_t> out;
    dmr_lc lc;
    uint8_t frag[4][32];
    unsigned seed = 12345;

    Station()
    {
        /* DMR's gain in dv_link: outer symbol at 1944 Hz */
        ysf_mod_init(&m, (23000 * 256 / 2700) * 1944 / 2700);
        ysf_mod_set_pulse(&m, YSF_PULSE_DMR);
        memset(&lc, 0, sizeof(lc));
        lc.flco = DMR_FLCO_GROUP;
        lc.dst = 2080;
        lc.src = 2081234;
        dmr_emb_lc_build(&lc, frag);
    }

    void dibits(const uint8_t *d, size_t n)
    {
        for (size_t i = 0; i < n; i++) {
            int16_t o[4];
            size_t k = ysf_mod_dibit(&m, d[i], o);

            out.insert(out.end(), o, o + k);
        }
    }

    void burst(const uint8_t *bits)
    {
        uint8_t d[DMR_BURST_DIBITS];

        dmr_bits_to_dibits(bits, DMR_BURST_DIBITS, d);
        dibits(d, DMR_BURST_DIBITS);
    }

    /* A CACH (its content does not matter here) */
    void cach()
    {
        uint8_t d[DMR_CACH_DIBITS];

        for (unsigned i = 0; i < DMR_CACH_DIBITS; i++) {
            seed = seed * 1103515245u + 12345u;
            d[i] = (uint8_t) ((seed >> 16) & 3u);
        }
        dibits(d, DMR_CACH_DIBITS);
    }

    void data(int sync, uint8_t dt)
    {
        uint8_t b[DMR_BURST_BITS];
        uint8_t info[12];

        memset(b, 0, sizeof(b));
        memset(info, 0, sizeof(info));
        if (dt == DMR_DT_LC_HEADER || dt == DMR_DT_TERMINATOR)
            dmr_full_lc_put(&lc, dt == DMR_DT_LC_HEADER
                                     ? DMR_MASK_LC_HEADER
                                     : DMR_MASK_TERMINATOR, info);
        dmr_bptc_put(b, info);
        dmr_slot_type_put(b, CC, dt);
        dmr_sync_put(b, sync);
        burst(b);
    }

    /* Voice burst n (A..F as 0..5) of a superframe */
    void voice(int sync, unsigned n)
    {
        uint8_t b[DMR_BURST_BITS];
        uint8_t ambe[3][9];

        memset(b, 0, sizeof(b));
        for (unsigned f = 0; f < 3; f++)
            for (unsigned i = 0; i < 9; i++) {
                seed = seed * 1103515245u + 12345u;
                ambe[f][i] = (uint8_t) (seed >> 16);
            }
        dmr_voice_put(b, ambe);
        if (n == 0) {
            dmr_sync_put(b, sync);
        } else if (n <= 4) {
            static const uint8_t lcss[4] = { 1, 3, 3, 2 };

            dmr_emb_put(b, CC, 0, lcss[n - 1]);
            dmr_emb_frag_put(b, frag[n - 1]);
        } else {
            dmr_emb_put(b, CC, 0, 0);
            dmr_emb_frag_put(b, NULL);
        }
        burst(b);
    }

    void fill()
    {
        uint8_t d[DMR_BURST_DIBITS];

        /* The fill's burst, after its CACH */
        for (unsigned i = 0; i < DMR_BURST_DIBITS; i++) {
            unsigned k = DMR_CACH_DIBITS + i;

            d[i] = (uint8_t) ((hs_fill[k >> 2] >> (6 - 2 * (k & 3))) & 3u);
        }
        dibits(d, DMR_BURST_DIBITS);
    }
};

enum Other { REPEATER_IDLE, HOTSPOT_FILL };

/*
 * idle_frames of nothing but idle, then a call on the first slot:
 * headers (unless late entry), voice superframes, terminators. The other
 * slot is idle all along.
 */
std::vector<int16_t> dmr_stream(Other other, unsigned idle_frames,
                                bool headers, unsigned superframes,
                                bool second = false)
{
    Station s;
    const bool rpt = other == REPEATER_IDLE;
    const int vsync = rpt ? DMR_SYNC_BS_VOICE : DMR_SYNC_MS_VOICE;
    const int dsync = rpt ? DMR_SYNC_BS_DATA : DMR_SYNC_MS_DATA;
    std::vector<int> call;   /* -1 idle, 100+dt data, 0..5 voice */

    for (unsigned i = 0; i < idle_frames; i++)
        call.push_back(-1);
    if (headers)
        for (unsigned i = 0; i < 3; i++)
            call.push_back(100 + DMR_DT_LC_HEADER);
    for (unsigned i = 0; i < superframes * 6; i++)
        call.push_back((int) (i % 6));
    for (unsigned i = 0; i < 2 && (headers || superframes); i++)
        call.push_back(100 + DMR_DT_TERMINATOR);
    for (unsigned i = 0; i < 10; i++)
        call.push_back(-1);

    for (int c : call) {
        if (second) {
            s.cach();
            rpt ? s.data(DMR_SYNC_BS_DATA, DMR_DT_IDLE) : s.fill();
        }
        s.cach();
        if (c < 0)
            rpt ? s.data(DMR_SYNC_BS_DATA, DMR_DT_IDLE) : s.fill();
        else if (c >= 100)
            s.data(dsync, (uint8_t) (c - 100));
        else
            s.voice(vsync, (unsigned) c);
        /* The other slot */
        if (!second) {
            s.cach();
            rpt ? s.data(DMR_SYNC_BS_DATA, DMR_DT_IDLE) : s.fill();
        }
    }
    return s.out;
}

/* Feed Auto 20 ms at a time; the time DMR was first heard, -1 never */
long long auto_finds_dmr(const std::vector<int16_t> &x, size_t skip)
{
    static uint32_t freq = 438000000;
    rtxStatus_t st;

    memset(&st, 0, sizeof(st));
    st.opMode = OPMODE_AUTO;
    st.opStatus = RX;
    /* A new frequency each time: nothing heard before */
    freq += 12500;
    st.rxFrequency = freq;
    st.sqlLevel = 3;
    fake_ms = 1000;
    dv_link_reset(DV_KIND_AUTO, 4800);

    const std::vector<int16_t> wide = to48k(x);

    for (size_t k = skip; k + 160 <= x.size(); k += 160) {
        auto_feed(&wide[6 * k], &st);
        if (dv_link_auto_heard() == DV_HEARD_DMR)
            return (long long) (k - skip) / 8;
    }
    return -1;
}

}  // namespace

TEST_CASE("Auto finds a repeater's DMR call next to its idle slot",
          "[dv][auto][dmr]")
{
  for (bool second : { false, true }) {
    /* With headers, and tuned in during the call (late entry) */
    std::vector<int16_t> x = dmr_stream(REPEATER_IDLE, 20, true, 20, second);
    long long t = auto_finds_dmr(x, 0);

    INFO("call on slot " << (second ? 2 : 1));
    INFO("found after " << t << " ms");
    REQUIRE(t >= 0);
    REQUIRE(t < 2500);

    for (size_t skip : { 23u * 288u * 5u / 3u, 40u * 288u * 5u / 3u,
                         61u * 288u * 5u / 3u }) {
        t = auto_finds_dmr(x, skip);
        INFO("late entry at sample " << skip << ": found after " << t
                                     << " ms");
        REQUIRE(t >= 0);
        REQUIRE(t < 1500);
    }
  }
}

TEST_CASE("Auto finds a hotspot's DMR call next to its fill burst",
          "[dv][auto][dmr]")
{
  for (bool second : { false, true }) {
    std::vector<int16_t> x = dmr_stream(HOTSPOT_FILL, 20, true, 20, second);
    long long t = auto_finds_dmr(x, 0);

    INFO("call on slot " << (second ? 2 : 1) << ", found after " << t
                         << " ms");
    REQUIRE(t >= 0);
    REQUIRE(t < 2500);

    t = auto_finds_dmr(x, 40u * 288u * 5u / 3u);
    INFO("late entry: found after " << t << " ms");
    REQUIRE(t >= 0);
    REQUIRE(t < 1500);
  }
}

/*
 * The same calls received with the other FM sense (every symbol
 * negated): an idle burst then shows a voice sync. Auto followed the
 * idle slot as if it were voice and never heard a call it entered late.
 */
TEST_CASE("Auto finds DMR received with the other FM sense",
          "[dv][auto][dmr]")
{
    for (Other o : { REPEATER_IDLE, HOTSPOT_FILL }) {
        for (bool second : { false, true }) {
            std::vector<int16_t> x = dmr_stream(o, 20, true, 20, second);

            for (auto &v : x)
                v = (int16_t) -v;
            for (size_t skip : { (size_t) 0, (size_t) (23u * 480u),
                                 (size_t) (40u * 480u) }) {
                long long t = auto_finds_dmr(x, skip);

                INFO((o == REPEATER_IDLE ? "repeater" : "hotspot")
                     << ", call on slot " << (second ? 2 : 1)
                     << ", from sample " << skip << ": found after " << t
                     << " ms");
                REQUIRE(t >= 0);
                REQUIRE(t < (skip ? 2000 : 2500));
            }
        }
    }
}

/* x played at rate times its speed: two clocks that differ */
std::vector<int16_t> resampled(const std::vector<int16_t> &x, double rate)
{
    std::vector<int16_t> y;

    for (double t = 0; t + 1 < x.size(); t += rate) {
        size_t i = (size_t) t;
        double f = t - (double) i;

        y.push_back((int16_t) (x[i] * (1 - f) + x[i + 1] * f));
    }
    return y;
}

/*
 * The radio's clock and the far one's 0.1 % apart. The timing loop's
 * integral term was cleared at each lock and only ran on the followed
 * slot: it never settled within a superframe, and the next superframe's
 * sync was missed. Most of these calls were never found.
 */
TEST_CASE("Auto finds DMR with the two clocks 0.1 % apart", "[dv][auto][dmr]")
{
    for (double rate : { 0.999, 1.001 }) {
        for (Other o : { REPEATER_IDLE, HOTSPOT_FILL }) {
            for (bool second : { false, true }) {
                std::vector<int16_t> x =
                    resampled(dmr_stream(o, 20, true, 20, second), rate);

                for (size_t skip : { (size_t) 0, (size_t) (23u * 480u),
                                     (size_t) (40u * 480u) }) {
                    long long t = auto_finds_dmr(x, skip);

                    INFO("rate " << rate << ", "
                         << (o == REPEATER_IDLE ? "repeater" : "hotspot")
                         << ", call on slot " << (second ? 2 : 1)
                         << ", from sample " << skip << ": found after "
                         << t << " ms");
                    REQUIRE(t >= 0);
                    /* 0.1 % is far worse than two crystals: found, more slowly */
                    REQUIRE(t < 6500);
                }
            }
        }
    }
}

/*
 * A repeater with no call sends idle bursts (and CSBKs) on both slots,
 * a data sync and a slot type in each: that is DMR too, which Auto
 * showed as FM.
 */
TEST_CASE("Auto finds a DMR repeater sending idle bursts only",
          "[dv][auto][dmr]")
{
    for (bool inv : { false, true }) {
        std::vector<int16_t> x = dmr_stream(REPEATER_IDLE, 100, false, 0);

        if (inv)
            for (auto &v : x)
                v = (int16_t) -v;
        for (size_t skip : { (size_t) 0, (size_t) 7777 }) {
            long long t = auto_finds_dmr(x, skip);

            INFO((inv ? "inverted" : "normal") << ", from sample " << skip
                 << ": found after " << t << " ms");
            REQUIRE(t >= 0);
            REQUIRE(t < 1000);
        }
    }
}

TEST_CASE("Auto takes no DMR on a hotspot's fill or on noise",
          "[dv][auto][dmr]")
{
    /* The fill burst has no sync: a hotspot without a call is no DMR */
    std::vector<int16_t> x = dmr_stream(HOTSPOT_FILL, 200, false, 0);

    REQUIRE(auto_finds_dmr(x, 0) < 0);

    /* A minute of noise on an open squelch */
    unsigned seed = 777;
    x.assign(8000 * 60, 0);
    for (auto &v : x) {
        int sum = 0;

        for (int i = 0; i < 4; i++) {
            seed = seed * 1103515245u + 12345u;
            sum += (int) ((seed >> 16) & 0x7fff) - 16384;
        }
        v = (int16_t) (sum / 4);
    }
    REQUIRE(auto_finds_dmr(x, 0) < 0);
}

namespace {

/*
 * What Auto hears in 48 kHz samples, fed 20 ms at a time: the first mode
 * it reports, and when (ms)
 */
int auto_heard_wide(const std::vector<int16_t> &wide,
                    long long *at = nullptr)
{
    static uint32_t freq = 439000000;
    rtxStatus_t st;

    memset(&st, 0, sizeof(st));
    st.opMode = OPMODE_AUTO;
    st.opStatus = RX;
    freq += 12500;
    st.rxFrequency = freq;
    st.sqlLevel = 3;
    fake_ms = 1000;
    dv_link_reset(DV_KIND_AUTO, 4800);

    for (size_t k = 0; k + 960 <= wide.size(); k += 960) {
        int h;

        auto_feed(&wide[k], &st);
        h = dv_link_auto_heard();
        if (h != DV_HEARD_NONE && h != DV_HEARD_FM) {
            if (at != nullptr)
                *at = fake_ms - 1000;
            return h;
        }
    }
    return DV_HEARD_NONE;
}

/* The same, of 8 kHz samples */
int auto_heard_first(const std::vector<int16_t> &x)
{
    return auto_heard_wide(to48k(x));
}

/* A C4FM call as a hotspot sends it: header, DN frames, terminator */
std::vector<int16_t> c4fm_stream(unsigned frames, uint8_t dt)
{
    ysf_mod m;
    std::vector<int16_t> out;
    uint8_t dch[20];
    uint8_t dch2[20];

    ysf_mod_init(&m, 23000 * 256 / 2700);
    ysf_mod_set_pulse(&m, YSF_PULSE_RRC);
    memset(dch, ' ', sizeof(dch));
    memcpy(dch, "F4ALT     F1ABC     ", 20);
    memcpy(dch2, dch, sizeof(dch2));
    for (unsigned i = 0; i < frames + 2; i++) {
        ysf_fich f;
        uint8_t frame[YSF_FRAME_BYTES];
        uint8_t d[YSF_FRAME_BYTES * 4];

        memset(&f, 0, sizeof(f));
        f.fi = (i == 0) ? YSF_FI_HEADER
             : (i == frames + 1) ? YSF_FI_TERMINATOR : YSF_FI_COMMUNICATION;
        f.dt = dt;
        f.ft = 7;
        f.fn = (uint8_t) ((i == 0 || i == frames + 1) ? 0 : (i - 1) % 8);
        ysf_frame_build(&f, dch, dch2, frame);
        ysf_bytes_to_dibits(frame, YSF_FRAME_BYTES, d);
        for (size_t j = 0; j < YSF_FRAME_BYTES * 4; j++) {
            int16_t o[4];
            size_t k = ysf_mod_dibit(&m, d[j], o);

            out.insert(out.end(), o, o + k);
        }
    }
    return out;
}

/* An M17 stream (sync + random payload), 40 ms frames */
std::vector<int16_t> m17_stream(unsigned frames, bool inverted)
{
    ysf_mod m;
    std::vector<int16_t> out;
    unsigned seed = 4242;
    auto put = [&](uint8_t dibit) {
        int16_t o[4];
        size_t k = ysf_mod_dibit(&m, inverted ? (dibit ^ 2u) : dibit, o);

        out.insert(out.end(), o, o + k);
    };
    auto word = [&](uint16_t w) {
        for (int i = 7; i >= 0; i--)
            put((uint8_t) ((w >> (2 * i)) & 3u));
    };

    /* M17's outer symbol at 2400 Hz */
    ysf_mod_init(&m, 23000 * 256 / 2400 * 2400 / 2700);
    for (unsigned i = 0; i < 96; i++)
        put((i & 1) ? 3 : 1);             /* preamble */
    for (unsigned f = 0; f <= frames; f++) {
        word(f == 0 ? 0x55F7u : 0xFF5Du); /* LSF, then stream frames */
        for (unsigned i = 0; i < 184; i++) {
            seed = seed * 1103515245u + 12345u;
            put((uint8_t) ((seed >> 16) & 3u));
        }
    }
    word(0x555Du);
    return out;
}

}  // namespace

TEST_CASE("Auto hears a hotspot's C4FM as C4FM, never as M17",
          "[dv][auto][ysf][m17]")
{
    for (uint8_t dt : { (uint8_t) YSF_DT_VD_MODE2, (uint8_t) YSF_DT_VD_MODE1,
                        (uint8_t) YSF_DT_VOICE_FR }) {
        std::vector<int16_t> x = c4fm_stream(40, dt);

        INFO("C4FM DT " << (unsigned) dt);
        REQUIRE(auto_heard_first(x) == DV_HEARD_YSF);
    }
}

TEST_CASE("Auto hears M17 in either FM sense", "[dv][auto][m17]")
{
    for (bool inv : { false, true }) {
        INFO("inverted " << inv);
        REQUIRE(auto_heard_first(m17_stream(20, inv)) == DV_HEARD_M17);
    }
}

namespace {

/* Dibits on the C4FM modem with P25's pulse and deviation */
std::vector<int16_t> p25_modulate(const std::vector<uint8_t> &d, bool inv)
{
    ysf_mod m;
    std::vector<int16_t> out;

    ysf_mod_init(&m, (23000 * 256 / 2700) * 1800 / 2700);
    ysf_mod_set_pulse(&m, YSF_PULSE_P25);
    for (uint8_t v : d) {
        int16_t o[4];
        size_t k = ysf_mod_dibit(&m, inv ? (uint8_t) (v ^ 2u) : v, o);

        out.insert(out.end(), o, o + k);
    }
    return out;
}

/* A P25 voice call: header, superframes of LDU1 + LDU2, terminator */
std::vector<uint8_t> p25_call_dibits(unsigned supers)
{
    std::vector<uint8_t> d;
    uint8_t buf[P25_LDU_SYMBOLS];
    uint8_t lc[9];
    unsigned seed = 99;
    unsigned n;

    n = p25Tx_hdu(0x293, 10200, 0, NULL, buf);
    d.insert(d.end(), buf, buf + n);
    p25Tx_lcGroup(10200, 1234567, 0, lc);
    for (unsigned s = 0; s < supers; s++) {
        for (int half = 0; half < 2; half++) {
            uint8_t v[P25_LDU_VOICE][P25_IMBE_BITS];

            for (auto &f : v)
                for (auto &b : f) {
                    seed = seed * 1103515245u + 12345u;
                    b = (uint8_t) ((seed >> 16) & 1u);
                }
            n = half ? p25Tx_ldu2(0x293, NULL, v, buf)
                     : p25Tx_ldu1(0x293, lc, v, buf);
            d.insert(d.end(), buf, buf + n);
        }
    }
    n = p25Tx_tdu(0x293, buf);
    d.insert(d.end(), buf, buf + n);
    return d;
}

std::vector<int16_t> p25_call(unsigned supers, bool inv)
{
    return p25_modulate(p25_call_dibits(supers), inv);
}

/* A control channel: trunking blocks back to back, no voice */
std::vector<uint8_t> p25_control_dibits(unsigned n)
{
    std::vector<uint8_t> d;
    uint8_t blk[3][P25_TSBK_BYTES];
    uint8_t buf[400];

    memset(blk, 0, sizeof(blk));
    for (unsigned i = 0; i < n; i++) {
        for (unsigned b = 0; b < 3; b++) {
            blk[b][0] = (uint8_t) (b == 2 ? 0x80 | 0x3A : 0x3B);
            blk[b][5] = (uint8_t) i;
        }
        unsigned len = p25Tx_tsdu(0x3A1, blk, 3, buf);

        d.insert(d.end(), buf, buf + len);
    }
    return d;
}

std::vector<int16_t> p25_control(unsigned n, bool inv)
{
    return p25_modulate(p25_control_dibits(n), inv);
}

/* Noise added to a signal, about 15 dB under the outer level */
void add_noise(std::vector<int16_t> &x, int amp)
{
    unsigned seed = 4242;

    for (auto &v : x) {
        int sum = 0;

        for (int i = 0; i < 4; i++) {
            seed = seed * 1103515245u + 12345u;
            sum += (int) ((seed >> 16) & 0x7fff) - 16384;
        }
        int y = v + sum * amp / (4 * 16384);

        v = (int16_t) (y > 32767 ? 32767 : y < -32768 ? -32768 : y);
    }
}

}  // namespace

/*
 * P25 was not in Auto at all (its receiver is the P25 mode's own): a P25
 * call played as FM. Auto now finds its frame sync and network ID and
 * hands the call to the P25 receiver.
 */
TEST_CASE("Auto hears a P25 call as P25, in either FM sense",
          "[dv][auto][p25]")
{
    for (bool inv : { false, true }) {
        std::vector<int16_t> x = p25_call(10, inv);

        INFO("inverted " << inv);
        REQUIRE(auto_heard_first(x) == DV_HEARD_P25);
        /* Entered late: from the middle of the call */
        std::vector<int16_t> late(x.begin() + (long) x.size() / 2, x.end());
        REQUIRE(auto_heard_first(late) == DV_HEARD_P25);
        /* With noise */
        add_noise(x, 6000);
        REQUIRE(auto_heard_first(x) == DV_HEARD_P25);
    }
}

TEST_CASE("Auto hears a P25 control channel as P25", "[dv][auto][p25]")
{
    for (bool inv : { false, true }) {
        INFO("inverted " << inv);
        REQUIRE(auto_heard_first(p25_control(20, inv)) == DV_HEARD_P25);
    }
}

TEST_CASE("Auto takes no other mode for P25", "[dv][auto][p25]")
{
    /* C4FM, DMR and noise are covered above: none of them is P25 */
    for (uint8_t dt : { (uint8_t) YSF_DT_VD_MODE2, (uint8_t) YSF_DT_VOICE_FR })
        REQUIRE(auto_heard_first(c4fm_stream(40, dt)) == DV_HEARD_YSF);
    REQUIRE(auto_heard_first(dmr_stream(REPEATER_IDLE, 20, true, 20)) ==
            DV_HEARD_DMR);
    REQUIRE(auto_heard_first(m17_stream(20, false)) == DV_HEARD_M17);
}

namespace {

typedef std::complex<double> cplx;

/*
 * On the air, then as the C62 receives: P25 as C4FM or LSM (simulcast,
 * CQPSK), noise, the 12.5 kHz IF filter and the FM discriminator, at
 * 48 kHz, after half a second of open squelch.
 */
struct Air {
    bool lsm;
    double cn;     /* Carrier to noise in the IF, dB */
    double offset; /* Hz */
    double ppm;    /* Between the two clocks */
};

const size_t AIR_NOISE = 24000;

std::vector<int16_t> on_air(const std::vector<uint8_t> &d, const Air &a,
                            unsigned seed)
{
    static const double lv[4] = { 1, 3, -1, -3 };
    const double IF = 6000;
    const int H = 80, T = 48;
    static std::vector<double> c4fm, rrc;
    std::vector<double> lp;
    const size_t n = AIR_NOISE + d.size() * 10 + 2 * H + 2400;
    std::vector<cplx> x(n, 0.0);
    std::vector<double> f(n, 0.0);
    std::vector<int16_t> out;
    double ph = 0;

    if (c4fm.empty())
        for (int i = -H; i <= H; i++) {
            double c = 0, r = 0;

            /* Raised cosine (its root for LSM), C4FM's x/sin(x) */
            for (double hz = 5; hz < 2880; hz += 10) {
                double g = hz <= 1920 ? 1 :
                    0.5 * (1 + cos(M_PI * (hz - 1920) / 960));
                double u = M_PI * hz / 4800;
                double w = cos(2 * M_PI * hz * i / 48000) * 10 / 2400;

                c += g * u / sin(u) * w;
                r += sqrt(g) * w;
            }
            c4fm.push_back(c);
            rrc.push_back(r);
        }

    for (size_t k = 0; k < d.size(); k++) {
        const size_t at = AIR_NOISE + 10 * k;

        if (a.lsm)
            ph += lv[d[k] & 3u] * M_PI / 4;
        const cplx c = std::polar(1.0, ph);

        for (int i = 0; i <= 2 * H; i++) {
            if (a.lsm)
                x[at + (size_t) i] += c * rrc[(size_t) i];
            else
                f[at + (size_t) i] += lv[d[k] & 3u] * 600 * c4fm[(size_t) i];
        }
    }
    std::mt19937 rng(seed);
    std::normal_distribution<double> g(0, 1);
    const double s = sqrt(pow(10, -a.cn / 10) / 2 * 24000 / IF);

    ph = 0;
    for (size_t i = 0; i < n; i++) {
        if (!a.lsm && i >= AIR_NOISE && i < n - 2400) {
            ph += 2 * M_PI * f[i] / 48000;
            x[i] = std::polar(1.0, ph);
        }
        x[i] *= std::polar(1.0, 2 * M_PI * a.offset * (double) i / 48000);
        x[i] += cplx(s * g(rng), s * g(rng));
    }
    for (int i = -T; i <= T; i++)
        lp.push_back((i ? sin(2 * M_PI * IF * i / 48000) / (M_PI * i)
                        : 2 * IF / 48000) *
                     (0.54 + 0.46 * cos(M_PI * i / T)));

    std::vector<double> disc;
    cplx last = 0;

    for (size_t i = 0; i + lp.size() <= n; i++) {
        cplx y = 0;

        for (size_t k = 0; k < lp.size(); k++)
            y += x[i + k] * lp[k];
        /* 6000 counts for the outer symbol, 1800 Hz */
        disc.push_back(std::arg(y * std::conj(last)) * 48000 / (2 * M_PI) *
                       6000 / 1800);
        last = y;
    }
    for (double t = 0; t + 1 < disc.size(); t += 1 + a.ppm * 1e-6) {
        size_t i = (size_t) t;
        double v = disc[i] + (disc[i + 1] - disc[i]) * (t - (double) i);

        out.push_back((int16_t) std::max(-32768.0, std::min(32767.0, v)));
    }
    return out;
}

}  // namespace

/*
 * Reported on 23/12/2026: P25 still not found by Auto on the radio, while
 * the P25 mode received it. Auto looked for it in one discriminator
 * sample out of six, unfiltered: lost under about 17 dB of carrier to
 * noise, 1 kHz off frequency, and on any simulcast (LSM) site.
 */
TEST_CASE("Auto hears P25 as it comes off the air", "[dv][auto][p25]")
{
    const Air airs[] = {
        { false, 30, 0, 0 },     { false, 15, 0, 0 },
        { false, 10, 0, 0 },     { false, 20, 1200, 0 },
        { false, 20, -1200, 0 }, { false, 15, 300, 300 },
        { true, 30, 0, 0 },      { true, 20, 0, 0 },
        { true, 15, -300, 100 },
    };
    const std::vector<uint8_t> call = p25_call_dibits(4);
    const std::vector<uint8_t> control = p25_control_dibits(20);

    for (const Air &a : airs)
        for (bool cc : { false, true })
            for (unsigned seed = 1; seed <= 3; seed++) {
                long long at = -1;
                int h = auto_heard_wide(on_air(cc ? control : call, a, seed),
                                        &at);

                INFO((cc ? "control" : "voice")
                     << (a.lsm ? ", LSM" : ", C4FM") << ", C/N " << a.cn
                     << " dB, offset " << a.offset << " Hz, " << a.ppm
                     << " ppm, seed " << seed << ": after " << at - 500
                     << " ms");
                CHECK(h == DV_HEARD_P25);
                /* Before Auto opens FM on it */
                CHECK(at - 500 < 1200);
            }
}

TEST_CASE("Auto takes no NXDN, D-STAR, FM or noise for P25",
          "[dv][auto][p25]")
{
    static int16_t wave[60 * 8192];
    const struct {
        int kind;
        int rate;
        int heard;
    } modes[] = { { DV_KIND_NXDN, 2400, DV_HEARD_NXDN },
                  { DV_KIND_NXDN, 4800, DV_HEARD_NONE },
                  { DV_KIND_DSTAR, 4800, DV_HEARD_DSTAR } };

    for (auto &m : modes) {
        rtxStatus_t st;
        size_t n = 0;

        memset(&st, 0, sizeof(st));
        st.opStatus = TX;
        strcpy(st.source_address, "F4ALT");
        dv_link_reset(m.kind, m.rate);
        for (int c = 0; c < 50 && n + 8192 <= sizeof(wave) / 2; c++)
            n += dv_link_tx(NULL, wave + n, 8192, &st);

        std::vector<int16_t> x(wave, wave + n);
        bool wide = dv_link_tx_sample_rate(m.kind) == 48000;
        int h = wide ? auto_heard_wide(x) : auto_heard_first(x);

        INFO("mode " << m.kind << " at " << m.rate << ", " << n
                     << " samples");
        REQUIRE(n > 8000);
        CHECK(h != DV_HEARD_P25);
        CHECK(h == m.heard);
    }

    /* A minute of open squelch, and one of a voice-like FM signal */
    std::mt19937 rng(5);
    std::normal_distribution<double> g(0, 1);
    std::vector<int16_t> noise(48000 * 60), voice(48000 * 60);

    for (size_t i = 0; i < noise.size(); i++) {
        double t = (double) i / 48000;
        double f0 = 130 + 40 * sin(2 * M_PI * 0.7 * t);
        double v = 0;

        noise[i] = (int16_t) std::max(-32767.0,
                                      std::min(32767.0, 9000 * g(rng)));
        for (int k = 1; k < 20; k++)
            v += sin(2 * M_PI * f0 * k * t) / (1 + abs(k - 5));
        voice[i] = (int16_t) (2500 * v * (0.6 + 0.4 * sin(18 * t)) +
                              300 * g(rng));
    }
    CHECK(auto_heard_wide(noise) != DV_HEARD_P25);
    CHECK(auto_heard_wide(voice) != DV_HEARD_P25);
}
