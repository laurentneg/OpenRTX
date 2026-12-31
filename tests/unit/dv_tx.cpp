/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Transmit side of dv_link (D-STAR, dPMR, C4FM, DMR) checked the way the far
 * end sees it: the samples dv_link_tx() makes, through a model of the
 * radio (a 40 Hz high-pass, as the C62 audio path has), into receivers
 * written here after the references the hotspot and dsd-fme use:
 *
 * - D-STAR: dsd-fme reads 21 frames after each data sync without looking
 *   for the end pattern; MMDVM takes the end pattern with at most one bit
 *   error in 48.
 * - dPMR: ETSI TS 102 658, decoded as dsd-fme (dpmr_voice.c, dpmr_data.c)
 *   and DSDcc (dpmr.cpp) do: descramble, de-interleave, Hamming (12,8)
 *   syndrome, CRC7 / CRC8, channel code table.
 * - C4FM: a root-raised cosine (0.2) matched filter, as MMDVM's YSFRX and
 *   dsd-fme's C4FM filter, then the YSF FICH and DCH decoders.
 *
 * The vocoder is not linked: voice frames are coded silence.
 */

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "core/dv_config.h"
#include "protocols/DMR/dmr.h"
#include "protocols/DPMR/dpmr.h"
#include "protocols/YSF/ysf.h"
#include "protocols/dv/gmsk.h"
#include "rtx/dv_link.h"
}

/* What dv_link needs from the platform */
extern "C" long long getTick()
{
    using namespace std::chrono;

    return duration_cast<milliseconds>(
               steady_clock::now().time_since_epoch())
        .count();
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

/* --- Channel and 4FSK receiver ------------------------------------- */

/* First-order 40 Hz high-pass at 8 kHz: the radio's audio path */
static std::vector<double> radio_path(const std::vector<int16_t> &x)
{
    const double a = 1.0 / (1.0 + 2.0 * M_PI * 40.0 / 8000.0);
    std::vector<double> y(x.size());
    double px = 0;
    double py = 0;

    for (size_t i = 0; i < x.size(); i++) {
        py = a * (py + x[i] - px);
        px = x[i];
        y[i] = py;
    }
    return y;
}

/* Root-raised cosine 0.2, t in symbols */
static double rrc(double t)
{
    const double a = 0.2;

    if (std::fabs(t) < 1e-9)
        return 1 - a + 4 * a / M_PI;
    if (std::fabs(std::fabs(t) - 1 / (4 * a)) < 1e-9)
        return a / std::sqrt(2.0) *
               ((1 + 2 / M_PI) * std::sin(M_PI / (4 * a)) +
                (1 - 2 / M_PI) * std::cos(M_PI / (4 * a)));
    return (std::sin(M_PI * t * (1 - a)) +
            4 * a * t * std::cos(M_PI * t * (1 + a))) /
           (M_PI * t * (1 - std::pow(4 * a * t, 2)));
}

struct Rx4fsk {
    std::vector<uint8_t> dibits;
    double eye_rms;     /* distance to the nearest level, in level units */
};

static uint8_t slice(double v)
{
    return v > 2 ? 1 : v > 0 ? 0 : v > -2 ? 2 : 3;
}

static double level_of(uint8_t d)
{
    static const double lv[4] = { 1, 3, -1, -3 };

    return lv[d & 3];
}

/*
 * Matched filter at the symbol instants (8 kHz samples, band-limited
 * below 4 kHz, so the filter is evaluated at any instant), offset and
 * level tracked from the decisions as a receiver does. Of ten phases
 * the one with the most open eye is kept. The eye is measured between
 * the first 64 symbols (acquisition) and the silent tail.
 */
static const size_t silent_tail = 400;      /* samples */

static Rx4fsk receive(const std::vector<double> &x, double sym_rate)
{
    const double sps = 8000.0 / sym_rate;
    const size_t nsym = (size_t) (x.size() / sps) - 8;
    const size_t eye_end = nsym - (size_t) (silent_tail / sps);
    Rx4fsk best;

    best.eye_rms = 1e9;
    for (int ph = 0; ph < 10; ph++) {
        std::vector<double> y(nsym);
        double peak = 0;

        for (size_t k = 0; k < nsym; k++) {
            double t = (k + ph / 10.0) * sps;
            long c = (long) t;
            double acc = 0;

            for (long m = c - (long) (8 * sps); m <= c + (long) (8 * sps);
                 m++) {
                if (m < 0 || m >= (long) x.size())
                    continue;
                acc += x[(size_t) m] * rrc((t - (double) m) / sps);
            }
            y[k] = acc;
            if (std::fabs(acc) > peak)
                peak = std::fabs(acc);
        }
        /* Offset and unit tracked on the decisions (time constant ~32) */
        double unit = peak / 3;
        double dc = 0;
        double err2 = 0;
        Rx4fsk r;

        r.dibits.resize(nsym);
        for (size_t k = 0; k < nsym; k++) {
            double v = (y[k] - dc) / unit;
            uint8_t d = slice(v);
            double e = v - level_of(d);

            r.dibits[k] = d;
            dc += e * unit / 32;
            unit += (std::fabs(v) - std::fabs(level_of(d))) * unit /
                    (32 * std::fabs(level_of(d)));
            if (k >= 64 && k < eye_end)
                err2 += e * e;
        }
        r.eye_rms = std::sqrt(err2 / (double) (eye_end - 64));
        if (r.eye_rms < best.eye_rms)
            best = r;
    }
    return best;
}

static size_t to_bits(const std::vector<uint8_t> &d, std::vector<uint8_t> &b)
{
    b.resize(2 * d.size());
    for (size_t i = 0; i < d.size(); i++) {
        b[2 * i] = (uint8_t) ((d[i] >> 1) & 1);
        b[2 * i + 1] = (uint8_t) (d[i] & 1);
    }
    return b.size();
}

static unsigned mismatch(const uint8_t *bits, const uint8_t *bytes,
                         unsigned nbits)
{
    unsigned e = 0;

    for (unsigned i = 0; i < nbits; i++)
        e += bits[i] != ((bytes[i >> 3] >> (7 - (i & 7))) & 1);
    return e;
}

/* --- D-STAR ------------------------------------------------------- */

static const uint8_t ds_eot[6] = { 0x55, 0x55, 0x55, 0x55, 0xc8, 0x7a };
static const uint8_t ds_dsync[24] = {
    1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 1, 0, 0, 0
};
static const uint8_t ds_scr[3] = { 0x70, 0x4f, 0x93 };

TEST_CASE("D-STAR call ends after a whole superframe", "[dstar][tx]")
{
    static int16_t wave[1 << 20];
    static uint8_t bits[1 << 17];

    /* PTT released at different places in a superframe */
    for (int calls = 100; calls < 142; calls += 7) {
        rtxStatus_t st;
        size_t n = 0;
        int c;

        memset(&st, 0, sizeof(st));
        dv_config_defaults(&st.dv, "F4ABC");
        memset(st.dv.dstar_msg, ' ', 20);
        memcpy(st.dv.dstar_msg, "C62", 3);
        dv_link_reset(DV_KIND_DSTAR, 4800);
        for (c = 0; c < calls; c++)
            n += dv_link_tx(NULL, wave + n, 8192, &st);
        dv_link_end();
        for (c = 0; c < 100 && !dv_link_finished(); c++)
            n += dv_link_tx(NULL, wave + n, 8192, &st);
        REQUIRE(dv_link_finished());
        /* dv_io: two silent halves, then the carrier drops */
        memset(wave + n, 0, 2 * 960 * sizeof(int16_t));
        n += 2 * 960;

        size_t nb = gmsk_demod(wave, n, bits, sizeof(bits));
        long last = -1;
        long eot = -1;

        for (size_t i = 0; i + 24 <= nb; i++)
            if (memcmp(bits + i, ds_dsync, 24) == 0)
                last = (long) i;
        for (size_t i = 0; i + 48 <= nb && eot < 0; i++) {
            unsigned e = 0;

            for (unsigned k = 0; k < 48; k++)
                e += bits[i + k] != ((ds_eot[k >> 3] >> (k & 7)) & 1u);
            if (e <= 1)     /* MMDVM's DStarRX */
                eot = (long) i;
        }
        REQUIRE(last > 0);
        REQUIRE(eot > last);
        /* Frames 1..20 of the last superframe, whole, then the end */
        REQUIRE(eot - (last + 24) == 20 * 96);

        /* dsd-fme: slow data of the 20 frames after the sync */
        uint8_t sd[20][3];
        char text[21];

        memset(text, '?', 20);
        text[20] = '\0';
        for (int j = 0; j < 20; j++)
            for (int b = 0; b < 3; b++) {
                uint8_t v = 0;

                for (int k = 0; k < 8; k++)
                    v |= (uint8_t) (bits[last + 24 + j * 96 + 72 + b * 8 + k]
                                    << k);
                sd[j][b] = (uint8_t) (v ^ ds_scr[b]);
            }
        for (int j = 0; j < 8; j += 2) {
            REQUIRE((sd[j][0] & 0xf0) == 0x40);
            memcpy(text + 5 * (sd[j][0] & 3), &sd[j][1], 2);
            memcpy(text + 5 * (sd[j][0] & 3) + 2, sd[j + 1], 3);
        }
        REQUIRE(std::string(text) == "C62                 ");
        for (int j = 8; j < 20; j += 2)
            REQUIRE((sd[j][0] & 0xf0) == 0x50);   /* header blocks */
    }
}

/* --- dPMR: reference decoder ---------------------------------------- */

/* dsd-fme ScrambledPMRBit(): x^9 + x^5 + 1 from all ones */
static void ref_descramble(uint8_t *bits, unsigned n)
{
    uint8_t s[9];

    for (int i = 0; i < 9; i++)
        s[i] = 1;
    for (unsigned i = 0; i < n; i++) {
        uint8_t t = s[4] ^ s[0];

        bits[i] ^= s[0];
        memmove(s, s + 1, 8);
        s[8] = t;
    }
}

/* DSDcc: received bit i goes to 12 * (i % cols) + i / cols */
static void ref_deinterleave(const uint8_t *in, unsigned cols, uint8_t *out)
{
    for (unsigned i = 0; i < 12 * cols; i++)
        out[12 * (i % cols) + i / cols] = in[i];
}

/* dsd-fme Hamming_12_8: syndrome to bit position (table 7.2) */
static bool ref_hamming(const uint8_t *in, unsigned blocks, uint8_t *out)
{
    static const uint8_t col[12] = { 0xE, 0x7, 0xA, 0x5, 0xB, 0xC,
                                     0x6, 0x3, 0x8, 0x4, 0x2, 0x1 };
    bool ok = true;

    for (unsigned b = 0; b < blocks; b++) {
        uint8_t syn = 0;

        for (unsigned i = 0; i < 12; i++)
            if (in[12 * b + i])
                syn ^= col[i];
        ok = ok && syn == 0;
        memcpy(out + 8 * b, in + 12 * b, 8);
    }
    return ok;
}

/* DSDcc checkCRC7 / checkCRC8: polynomial division, register at zero */
static bool ref_crc(const uint8_t *bits, unsigned n, unsigned width,
                    const uint8_t *poly_taps, unsigned ntaps)
{
    std::vector<uint8_t> w(bits, bits + n);

    w.resize(n + width, 0);
    for (unsigned i = 0; i < n; i++)
        if (w[i]) {
            w[i] = 0;
            for (unsigned t = 0; t < ntaps; t++)
                w[i + poly_taps[t]] ^= 1;
        }
    return memcmp(&w[n], bits + n, width) == 0;
}

static bool ref_crc7(const uint8_t *bits, unsigned n)
{
    static const uint8_t taps[2] = { 4, 7 };     /* x^3, 1 */

    return ref_crc(bits, n, 7, taps, 2);
}

static bool ref_crc8(const uint8_t *bits, unsigned n)
{
    static const uint8_t taps[3] = { 6, 7, 8 };  /* x^2, x, 1 */

    return ref_crc(bits, n, 8, taps, 3);
}

static uint32_t field(const uint8_t *bits, unsigned at, unsigned len)
{
    uint32_t v = 0;

    for (unsigned i = 0; i < len; i++)
        v = (v << 1) | bits[at + i];
    return v;
}

/* dsd-fme GetdPmrColorCode(), first entries of its table */
static int ref_colour(const uint8_t *bits)
{
    static const uint32_t code[8] = { 0x575F77, 0x577577, 0x57DD75,
                                      0x57F775, 0x55577D, 0x557D7D,
                                      0x55D57F, 0x55FF7F };
    uint32_t v = field(bits, 0, 24) | 0x555555;

    for (int i = 0; i < 8; i++)
        if (v == code[i])
            return i;
    return -1;
}

static const uint8_t fs1[6] = { 0x57, 0xff, 0x5f, 0x75, 0xd5, 0x77 };
static const uint8_t fs2[3] = { 0x5f, 0xf7, 0x7d };
static const uint8_t fs3[3] = { 0x7d, 0xdf, 0xf5 };
static const uint8_t ambe_silence[9] = {
    0xb9, 0xe8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2a, 0x6b
};

TEST_CASE("dPMR dialled numbers map to air interface IDs", "[dpmr]")
{
    /* ETSI TS 102 658 table A.2 */
    REQUIRE(dpmr_ai_id(1234567) == 0x1B91FD);
    REQUIRE(dpmr_ai_id(123460) == 0x02C00B);
    REQUIRE(dpmr_ai_number(0x1B91FD) == 1234567);
    /* Clause 6.1.5.1: 446.103125 MHz, 6.25 kHz raster: CC 16 */
    REQUIRE(dpmr_channel_code(446103125) == 16);
    REQUIRE(dpmr_channel_code(446100000) == 16);
}

TEST_CASE("dPMR call decodes with a reference receiver", "[dpmr][tx]")
{
    static int16_t wave[1 << 18];
    rtxStatus_t st;
    size_t n = 0;
    int c;

    memset(&st, 0, sizeof(st));
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.dpmr_own = 1234567;
    st.dv.dpmr_called = 1234567;
    st.txFrequency = 446006250;     /* PMR446 channel 1: channel code 1 */
    dv_link_reset(DV_KIND_DPMR, 2400);
    REQUIRE(dv_link_tx_sample_rate(DV_KIND_DPMR) == 8000);
    for (c = 0; c < 6; c++)         /* header and 5 payload frames */
        n += dv_link_tx(NULL, wave + n, 4096, &st);
    dv_link_end();
    for (c = 0; c < 10 && !dv_link_finished(); c++)
        n += dv_link_tx(NULL, wave + n, 4096, &st);
    REQUIRE(dv_link_finished());
    n += dv_link_tx_flush(wave + n, 64);

    std::vector<int16_t> x(wave, wave + n);

    x.resize(n + silent_tail, 0);
    Rx4fsk rx = receive(radio_path(x), 2400);
    INFO("eye rms " << rx.eye_rms);
    REQUIRE(rx.eye_rms < 0.3);
    std::vector<uint8_t> b;
    size_t nb = to_bits(rx.dibits, b);

    /* Header: FS1, HI0, CC, HI1 */
    size_t at = 0;

    while (at + 48 <= nb && mismatch(&b[at], fs1, 48) > 2)
        at++;
    REQUIRE(at + 384 <= nb);
    at += 48;
    for (int copy = 0; copy < 2; copy++) {
        uint8_t raw[120];
        uint8_t de[120];
        uint8_t hi[80];

        memcpy(raw, &b[at + copy * 144], 120);
        ref_descramble(raw, 120);
        ref_deinterleave(raw, 10, de);
        REQUIRE(ref_hamming(de, 10, hi));
        REQUIRE(ref_crc8(hi, 72));
        REQUIRE(field(hi, 0, 4) == 0);                  /* MT */
        REQUIRE(field(hi, 4, 24) == 0x1B91FD);          /* called */
        REQUIRE(field(hi, 28, 24) == dpmr_ai_id(1234567));
        REQUIRE(field(hi, 52, 3) == 0);                 /* voice */
    }
    REQUIRE(ref_colour(&b[at + 120]) == 1);
    at += 264;

    /* Superframes: FS2 or CC, CCH, 4 TCH, until FS3 */
    unsigned frames = 0;
    uint32_t called = 0;
    uint32_t own = 0;

    while (at + 24 <= nb && mismatch(&b[at], fs3, 24) > 2) {
        REQUIRE(at + 384 <= nb);
        if ((frames & 1) == 0)
            REQUIRE(mismatch(&b[at], fs2, 24) <= 2);
        else
            REQUIRE(ref_colour(&b[at]) == 1);

        uint8_t raw[72];
        uint8_t de[72];
        uint8_t cch[48];

        memcpy(raw, &b[at + 24], 72);
        ref_descramble(raw, 72);
        ref_deinterleave(raw, 6, de);
        REQUIRE(ref_hamming(de, 6, cch));
        REQUIRE(ref_crc7(cch, 41));
        REQUIRE(field(cch, 0, 2) == frames % 4);        /* FN */
        REQUIRE(field(cch, 14, 3) == 0);                /* voice */
        REQUIRE(field(cch, 17, 2) != 3);                /* no scrambler */
        switch (frames % 4) {
            case 0: called = field(cch, 2, 12) << 12; break;
            case 1: called |= field(cch, 2, 12); break;
            case 2: own = field(cch, 2, 12) << 12; break;
            default: own |= field(cch, 2, 12); break;
        }
        for (int v = 0; v < 4; v++)
            REQUIRE(mismatch(&b[at + 96 + 72 * v], ambe_silence, 72) == 0);
        at += 384;
        frames++;
    }
    REQUIRE(frames >= 8);
    REQUIRE(frames % 4 == 0);           /* the last superframe is whole */
    REQUIRE(called == 0x1B91FD);
    REQUIRE(own == dpmr_ai_id(1234567));

    /* End: FS3, END0, END1 */
    REQUIRE(at + 96 <= nb);
    for (int copy = 0; copy < 2; copy++) {
        uint8_t raw[36];
        uint8_t end[24];

        memcpy(raw, &b[at + 24 + 36 * copy], 36);
        ref_descramble(raw, 36);
        REQUIRE(ref_hamming(raw, 3, end));
        REQUIRE(ref_crc7(end, 17));
        REQUIRE(field(end, 0, 2) == 0);                 /* normal end */
    }
}

/* --- C4FM --------------------------------------------------------- */

static void ysf_call(int dt, int narrow, std::vector<int16_t> &x)
{
    static int16_t wave[1 << 19];
    rtxStatus_t st;
    size_t n = 0;
    int c;

    memset(&st, 0, sizeof(st));
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.ysf_dt = (uint8_t) dt;
    st.dv.ysf_narrow = (uint8_t) narrow;
    memcpy(st.dv.ysf_src, "F4ABC     ", 10);
    memcpy(st.dv.ysf_dest, "ALL       ", 10);
    dv_link_reset(DV_KIND_YSF, 4800);
    for (c = 0; c < 30; c++)
        n += dv_link_tx(NULL, wave + n, 4096, &st);
    dv_link_end();
    for (c = 0; c < 5 && !dv_link_finished(); c++)
        n += dv_link_tx(NULL, wave + n, 4096, &st);
    n += dv_link_tx_flush(wave + n, 64);
    x.assign(wave, wave + n);
    x.resize(n + silent_tail, 0);
}

TEST_CASE("C4FM transmit decodes through a root-raised cosine receiver",
          "[ysf][tx]")
{
    static const struct {
        int dt;
        int narrow;
    } cases[] = { { YSF_DT_VD_MODE2, 0 }, { YSF_DT_VD_MODE2, 1 },
                  { YSF_DT_VD_MODE1, 0 }, { YSF_DT_VD_MODE1, 1 } };

    for (const auto &tc : cases) {
        std::vector<int16_t> x;

        ysf_call(tc.dt, tc.narrow, x);
        Rx4fsk rx = receive(radio_path(x), 4800);
        INFO("DT " << tc.dt << " narrow " << tc.narrow << " eye rms "
                   << rx.eye_rms);
        REQUIRE(rx.eye_rms < 0.2);

        unsigned frames = 0;
        unsigned good = 0;
        size_t k = 0;
        std::vector<int> fis;
        unsigned comm = 0;

        while (k + YSF_FRAME_DIBITS <= rx.dibits.size()) {
            uint8_t by[YSF_FRAME_BYTES];

            ysf_dibits_to_bytes(&rx.dibits[k], YSF_FRAME_DIBITS, by);
            if (ysf_sync_errors(by) > 2) {
                k++;
                continue;
            }
            ysf_fich f;
            uint8_t d[20];
            uint8_t d2[20];
            unsigned dl;

            frames++;
            if (ysf_frame_decode(by, &f, d, d2, &dl)) {
                good++;
                fis.push_back(f.fi);
                if (f.fi == YSF_FI_COMMUNICATION)
                    comm++;
            }
            k += YSF_FRAME_DIBITS;
        }
        INFO("frames " << frames << " FICH and DCH good " << good);
        REQUIRE(frames >= 30);
        REQUIRE(good == frames);
        /* The call ends with two terminator frames (OpenWebRX) */
        REQUIRE(fis.size() >= 3);
        REQUIRE(fis[fis.size() - 1] == YSF_FI_TERMINATOR);
        REQUIRE(fis[fis.size() - 2] == YSF_FI_TERMINATOR);
        REQUIRE(fis[fis.size() - 3] == YSF_FI_COMMUNICATION);
        /* 30 calls: 2 headers, 28 frames, then one of silence */
        REQUIRE(comm == 29);
    }
}

/* --- DMR ------------------------------------------------------------ */

/* A call on the channel's timeslot: 0 TS1, 1 TS2; -1 a channel never set */
static std::vector<int16_t> dmr_call(int slot, bool repeater = false)
{
    std::vector<int16_t> x;
    int16_t out[1024];
    rtxStatus_t st;

    memset(&st, 0, sizeof(st));
    st.rxFrequency = 438000000;
    st.txFrequency = repeater ? 430400000 : 438000000;
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.nxdn_96 = (slot < 0) ? 0 : (uint8_t) (0x80 | (slot ? 0 : 0x20));
    dv_link_reset(DV_KIND_DMR, 4800);
    for (int c = 0; c < 40; c++) {
        size_t n = dv_link_tx(NULL, out, 1024, &st);
        x.insert(x.end(), out, out + n);
    }
    dv_link_end();
    for (int c = 0; c < 12 && !dv_link_finished(); c++) {
        size_t n = dv_link_tx(NULL, out, 1024, &st);
        x.insert(x.end(), out, out + n);
    }
    size_t n = dv_link_tx_flush(out, 64);
    x.insert(x.end(), out, out + n);
    x.resize(x.size() + silent_tail, 0);
    return x;
}

/* Where a sync word stands in the dibits, with at most 3 dibits wrong */
static unsigned dmr_syncs(const std::vector<uint8_t> &d, int type)
{
    uint8_t burst[DMR_BURST_BITS] = { 0 };
    unsigned hits = 0;

    dmr_sync_put(burst, type);
    for (size_t k = 0; k + 24 <= d.size(); k++) {
        unsigned bad = 0;

        for (int i = 0; i < 24; i++)
            bad += d[k + i] != (burst[108 + 2 * i] << 1 | burst[109 + 2 * i]);
        hits += bad <= 3;
    }
    return hits;
}

/*
 * digiham (OpenWebRX) knows the base station and mobile syncs only: with
 * the direct-mode syncs it stayed silent. MMDVM hotspots take the mobile
 * and the direct-mode TS2 ones: none may go out on TS1.
 */
/*
 * Through a repeater or a duplex hotspot (TX and RX differ): an idle
 * duplex MMDVM takes nothing but a BS_Dwn_Act CSBK, so the call opens
 * with six of them, then the mobile syncs on either slot.
 */
TEST_CASE("DMR transmit wakes a repeater first", "[dmr][tx]")
{
    for (int slot : { 0, 1 }) {
        Rx4fsk rx = receive(radio_path(dmr_call(slot, true)), 4800);
        const std::vector<uint8_t> &d = rx.dibits;

        REQUIRE(dmr_syncs(d, DMR_SYNC_MS_DATA) == 6 + 3 + 2);
        REQUIRE(dmr_syncs(d, DMR_SYNC_MS_VOICE) >= 6);
        for (int t : { DMR_SYNC_TS1_DATA, DMR_SYNC_TS1_VOICE,
                       DMR_SYNC_TS2_DATA, DMR_SYNC_TS2_VOICE,
                       DMR_SYNC_BS_DATA, DMR_SYNC_BS_VOICE })
            REQUIRE(dmr_syncs(d, t) == 0);

        /* The first data bursts: CSBKs, BS_Dwn_Act from the radio ID */
        uint8_t ref[DMR_BURST_BITS] = { 0 };
        unsigned csbk = 0, first = 0;
        dmr_sync_put(ref, DMR_SYNC_MS_DATA);
        for (size_t k = 54; k + 78 <= d.size(); k++) {
            unsigned bad = 0;
            for (int i = 0; i < 24; i++)
                bad += d[k + i] != (ref[108 + 2 * i] << 1 | ref[109 + 2 * i]);
            if (bad > 3)
                continue;
            uint8_t bits[DMR_BURST_BITS], info[12], cc, dt;
            dmr_dibits_to_bits(&d[k - 54], DMR_BURST_DIBITS, bits);
            REQUIRE(dmr_slot_type_get(bits, &cc, &dt) >= 0);
            REQUIRE(cc == 0); /* nxdn_96 0x80 | ts: colour code 0 */
            if (dt != DMR_DT_CSBK) {
                first = 1;
                continue;
            }
            REQUIRE(first == 0); /* all before the headers */
            REQUIRE(dmr_bptc_get(bits, info) >= 0);
            REQUIRE(info[0] == 0xB8);
            REQUIRE(info[1] == 0);
            uint32_t src = (uint32_t) info[7] << 16 | info[8] << 8 | info[9];
            REQUIRE(src == 1); /* dv_config_defaults: DMR ID 1 */
            uint16_t crc = 0;
            for (int i = 0; i < 10; i++) {
                crc ^= (uint16_t) info[i] << 8;
                for (int b = 0; b < 8; b++)
                    crc = (crc & 0x8000) ? (uint16_t) ((crc << 1) ^ 0x1021)
                                         : (uint16_t) (crc << 1);
            }
            crc = (uint16_t) (~crc ^ 0xA5A5);
            REQUIRE(info[10] == (crc >> 8));
            REQUIRE(info[11] == (crc & 0xFF));
            csbk++;
        }
        REQUIRE(csbk == 6);
    }
}

/* Where the first mobile data sync starts in the dibits, or -1 */
static long dmr_first_sync(const std::vector<uint8_t> &d)
{
    uint8_t ref[DMR_BURST_BITS] = { 0 };

    dmr_sync_put(ref, DMR_SYNC_MS_DATA);
    for (size_t k = 0; k + 24 <= d.size(); k++) {
        unsigned bad = 0;
        for (int i = 0; i < 24; i++)
            bad += d[k + i] != (ref[108 + 2 * i] << 1 | ref[109 + 2 * i]);
        if (bad <= 3)
            return (long) k;
    }
    return -1;
}

/*
 * The repeater woken, the call is timed on its downlink: a downlink
 * sync 30 ms later puts the first burst 144 symbols later (mod 288),
 * and a wake-up alone is the six CSBKs and nothing else.
 */
TEST_CASE("DMR transmit timed on a repeater's downlink", "[dmr][tx]")
{
    dv_link_dmr_plan(0, 0, 1, getTick() + 100, 0, 0);
    Rx4fsk a = receive(radio_path(dmr_call(1, true)), 4800);
    dv_link_dmr_plan(0, 0, 1, getTick() + 130, 0, 0);
    Rx4fsk b = receive(radio_path(dmr_call(1, true)), 4800);
    long sa = dmr_first_sync(a.dibits), sb = dmr_first_sync(b.dibits);

    REQUIRE(sa >= 0);
    REQUIRE(sb >= 0);
    long diff = ((sb - sa) % 288 + 288) % 288;
    REQUIRE(diff >= 144 - 10);
    REQUIRE(diff <= 144 + 10);
    /* Not woken again: three headers first */
    REQUIRE(dmr_syncs(a.dibits, DMR_SYNC_MS_DATA) == 3 + 2);

    dv_link_dmr_plan(1, 1, 0, 0, 0, 0);
    Rx4fsk w = receive(radio_path(dmr_call(1, true)), 4800);
    REQUIRE(dmr_syncs(w.dibits, DMR_SYNC_MS_DATA) == 6);
    REQUIRE(dmr_syncs(w.dibits, DMR_SYNC_MS_VOICE) == 0);
}

/* With the TS gate, dv_link says where its bursts are in the stream */
TEST_CASE("DMR transmit tells where its bursts are", "[dmr][tx]")
{
    std::vector<int16_t> x;
    int16_t out[1024];
    rtxStatus_t st;
    uint32_t first = 0, period = 0, len = 0;
    int gated = 0;

    memset(&st, 0, sizeof(st));
    st.rxFrequency = 438000000;
    st.txFrequency = 430400000;
    dv_config_defaults(&st.dv, "F4ABC");
    st.dv.nxdn_96 = 0x80;
    dv_link_dmr_plan(0, 0, 1, getTick() + 100, 0, 1);
    dv_link_reset(DV_KIND_DMR, 4800);
    for (int c = 0; c < 40; c++) {
        size_t n = dv_link_tx(NULL, out, 1024, &st);
        x.insert(x.end(), out, out + n);
        if (c == 0)
            gated = dv_link_dmr_gate(&first, &period, &len);
    }
    dv_link_end();
    for (int c = 0; c < 12 && !dv_link_finished(); c++) {
        size_t n = dv_link_tx(NULL, out, 1024, &st);
        x.insert(x.end(), out, out + n);
    }
    x.resize(x.size() + silent_tail, 0);

    REQUIRE(gated);
    REQUIRE(period == 480);
    REQUIRE(len == 240);
    Rx4fsk rx = receive(radio_path(x), 4800);
    long s = dmr_first_sync(rx.dibits);
    long want = (long) (first + 10) * 3 / 5 + 54;
    INFO("sync at " << s << ", burst says " << want);
    REQUIRE(s >= want - 3);
    REQUIRE(s <= want + 3);
    /* The delay to the air moves it, 8 samples a ms */
    uint32_t first0 = first;
    dv_link_dmr_plan(0, 0, 1, getTick() + 100, 0, 1 + 10);
    dv_link_reset(DV_KIND_DMR, 4800);
    dv_link_tx(NULL, out, 1024, &st);
    REQUIRE(dv_link_dmr_gate(&first, &period, &len));
    long moved = (long) first - (long) first0;
    REQUIRE(moved >= 80 - 8);
    REQUIRE(moved <= 80 + 8);
    /* Not asked for: no gate */
    dv_link_dmr_plan(0, 0, 1, getTick() + 100, 0, 0);
    dv_link_reset(DV_KIND_DMR, 4800);
    dv_link_tx(NULL, out, 1024, &st);
    REQUIRE(dv_link_dmr_gate(&first, &period, &len) == 0);
}

TEST_CASE("DMR transmit uses the mobile syncs on TS2", "[dmr][tx]")
{
    for (int slot : { -1, 1 }) {
        Rx4fsk rx = receive(radio_path(dmr_call(slot)), 4800);

        INFO("slot " << slot << " eye rms " << rx.eye_rms);
        REQUIRE(rx.eye_rms < 0.2);
        /* Three headers and two terminators, one voice sync in six */
        REQUIRE(dmr_syncs(rx.dibits, DMR_SYNC_MS_DATA) == 5);
        REQUIRE(dmr_syncs(rx.dibits, DMR_SYNC_MS_VOICE) == 7);
        for (int t : { DMR_SYNC_TS1_DATA, DMR_SYNC_TS1_VOICE,
                       DMR_SYNC_TS2_DATA, DMR_SYNC_TS2_VOICE,
                       DMR_SYNC_BS_DATA, DMR_SYNC_BS_VOICE })
            REQUIRE(dmr_syncs(rx.dibits, t) == 0);
    }
}

TEST_CASE("DMR transmit on TS1 can be followed by digiham", "[dmr][tx]")
{
    Rx4fsk rx = receive(radio_path(dmr_call(0)), 4800);
    const std::vector<uint8_t> &d = rx.dibits;

    INFO("eye rms " << rx.eye_rms);
    REQUIRE(rx.eye_rms < 0.2);
    REQUIRE(dmr_syncs(d, DMR_SYNC_TS1_DATA) == 5);
    /* Superframes 0 and 4 of 0..5 carry the repeater's voice sync */
    REQUIRE(dmr_syncs(d, DMR_SYNC_TS1_VOICE) == 4);
    REQUIRE(dmr_syncs(d, DMR_SYNC_BS_VOICE) == 2);
    /* TS2: an idle burst every frame, the last one cut by the tail */
    REQUIRE(dmr_syncs(d, DMR_SYNC_BS_DATA) >= 45);
    for (int t : { DMR_SYNC_MS_DATA, DMR_SYNC_MS_VOICE, DMR_SYNC_TS2_DATA,
                   DMR_SYNC_TS2_VOICE })
        REQUIRE(dmr_syncs(d, t) == 0);

    /* Slot numbers before the bursts: TS1 for voice, TS2 for idle */
    uint8_t voice[DMR_BURST_BITS] = { 0 };
    uint8_t idle[DMR_BURST_BITS] = { 0 };
    unsigned seen[2] = { 0, 0 };
    unsigned named = 0;

    dmr_sync_put(voice, DMR_SYNC_BS_VOICE);
    dmr_sync_put(idle, DMR_SYNC_BS_DATA);
    for (size_t k = 66; k + 24 <= d.size(); k++) {
        unsigned bad_v = 0;
        unsigned bad_i = 0;

        for (int i = 0; i < 24; i++) {
            bad_v += d[k + i] != (voice[108 + 2 * i] << 1
                                  | voice[109 + 2 * i]);
            bad_i += d[k + i] != (idle[108 + 2 * i] << 1 | idle[109 + 2 * i]);
        }
        if (bad_v == 0) {
            seen[0]++;
            REQUIRE(dmr_cach_slot(&d[k - 66]) == 0);
        }
        if (bad_i == 0) {
            seen[1]++;
            named += dmr_cach_slot(&d[k - 66]) == 0;
        }
    }
    /* The first terminator; the first header has no symbols before it */
    REQUIRE(named == 1);
    REQUIRE(seen[0] == 2);
    REQUIRE(seen[1] == dmr_syncs(d, DMR_SYNC_BS_DATA) - 1);
}
