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
#include <cstring>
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

    for (size_t k = skip; k + 160 <= x.size(); k += 160) {
        fake_ms += 20;
        dv_link_rx(&x[k], 160, &st);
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

/* What Auto hears in x, fed 20 ms at a time: the first mode it reports */
int auto_heard_first(const std::vector<int16_t> &x)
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

    for (size_t k = 0; k + 160 <= x.size(); k += 160) {
        int h;

        fake_ms += 20;
        dv_link_rx(&x[k], 160, &st);
        h = dv_link_auto_heard();
        if (h != DV_HEARD_NONE && h != DV_HEARD_FM)
            return h;
    }
    return DV_HEARD_NONE;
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
std::vector<int16_t> p25_call(unsigned supers, bool inv)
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
    return p25_modulate(d, inv);
}

/* A control channel: trunking blocks back to back, no voice */
std::vector<int16_t> p25_control(unsigned n, bool inv)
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
    return p25_modulate(d, inv);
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
 * P25 was not in Auto at all (its receiver is the P25 mode's own): a
 * P25 call played as FM. The C4FM receiver now finds its frame sync
 * and network ID and hands the call to the P25 receiver.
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
