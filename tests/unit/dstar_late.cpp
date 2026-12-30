/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * D-STAR call joined after its radio header (dual watch, scan): the
 * callsign comes from the header repeated in the slow data. The slow
 * data has no error correction and the header fills nearly a whole
 * superframe, so on a weak signal it hardly ever comes whole.
 *
 * The transmitter here lays the slow data out as the ircDDBGateway
 * encoder and MMDVMHost's late entry expect it: the message in one
 * superframe, the header at the start of the next one.
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <vector>
#include <stdint.h>

extern "C" {
#include "core/dsp.h"
#include "core/dv_config.h"
#include "protocols/DSTAR/dstar.h"
#include "protocols/mbe_codec.h"
#include "rtx/dv_link.h"
}

static long long now_ms;

extern "C" long long getTick()
{
    return now_ms;
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

/* --- No vocoder ---------------------------------------------------- */

extern "C" bool mbe_available(void)
{
    return false;
}

extern "C" bool mbe_can_encode(int kind)
{
    (void) kind;
    return false;
}

extern "C" int mbe_encode(int kind, const int16_t *pcm, uint8_t *bits)
{
    (void) kind;
    (void) pcm;
    (void) bits;
    return -1;
}

extern "C" int mbe_decode(int kind, const uint8_t *bits, int16_t *pcm)
{
    (void) kind;
    (void) bits;
    (void) pcm;
    return -1;
}

extern "C" int mbe_decode_ambe49(const uint8_t *parms, int16_t *pcm)
{
    (void) parms;
    (void) pcm;
    return -1;
}

extern "C" int mbe_encode_ambe49(const int16_t *pcm, uint8_t *parms)
{
    (void) pcm;
    (void) parms;
    return -1;
}

extern "C" int mbe_decode_imbe_vw(const uint8_t *air, int16_t *pcm)
{
    (void) air;
    (void) pcm;
    return -1;
}

extern "C" int mbe_prepare_imbe_vw(void)
{
    return -1;
}

extern "C" int mbe_encode_imbe_vw(const int16_t *pcm, uint8_t *air)
{
    (void) pcm;
    (void) air;
    return -1;
}

extern "C" int mbe_encode_imbe_p25(const int16_t *pcm, uint8_t *bits)
{
    (void) pcm;
    (void) bits;
    return -1;
}

/* --- The call ------------------------------------------------------ */

static uint32_t seed;

static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static dstar_header_t header(const char *my)
{
    dstar_header_t h;

    memset(&h, 0, sizeof(h));
    memcpy(h.rpt2, "F4ALT  G", 8);
    memcpy(h.rpt1, "F4ALT  B", 8);
    memcpy(h.ur, "CQCQCQ  ", 8);
    memcpy(h.my, my, 8);
    memcpy(h.sfx, "ID52", 4);
    return h;
}

/* One superframe of slow data: message (even) or header (odd). */
static void slow_superframe(const uint8_t raw[41], bool msg, uint8_t out[60])
{
    static const char text[21] = "73 de Phil JN13RK   ";

    memset(out, 0x66, 60);
    if (msg) {
        for (unsigned b = 0; b < 4; b++) {
            out[6 * b] = (uint8_t) (0x40 + b);
            memcpy(out + 6 * b + 1, text + 5 * b, 5);
        }
        return;
    }
    for (unsigned b = 0; b < 9; b++) {
        unsigned len = b < 8 ? 5 : 1;

        out[6 * b] = (uint8_t) (0x50 + len);
        memcpy(out + 6 * b + 1, raw + 5 * b, len);
    }
}

/*
 * Frames of a call already on, starting inside a superframe, with bit
 * errors (per 10000).
 */
static void call_bits(std::vector<uint8_t> &bits, const uint8_t raw[41],
                      unsigned superframes, unsigned ber)
{
    static const uint8_t sync[3] = { 0x55, 0x2d, 0x16 };
    static const uint8_t scr[3] = { 0x70, 0x4f, 0x93 };

    for (unsigned f = 13; f < superframes * 21; f++) {
        uint8_t slow[60];
        uint8_t d[3];
        unsigned k = f % 21;

        slow_superframe(raw, ((f / 21) & 1) == 0, slow);
        for (unsigned i = 0; i < 3; i++)
            d[i] = k == 0 ? sync[i]
                          : (uint8_t) (slow[3 * (k - 1) + i] ^ scr[i]);
        for (unsigned i = 0; i < 72; i++)
            bits.push_back(rnd() & 1);
        for (unsigned i = 0; i < 24; i++) {
            uint8_t b = (d[i >> 3] >> (i & 7)) & 1;

            if (rnd() % 10000 < ber)
                b ^= 1;
            bits.push_back(b);
        }
    }
}

/* Received at 8 kHz, 20 ms blocks. @return ms to the callsign, or -1. */
static long listen(const std::vector<uint8_t> &bits, rtxStatus_t *st,
                   const char *my)
{
    std::vector<int16_t> wave;
    long long start = now_ms;
    size_t n = bits.size() * 5 / 3;

    for (size_t s = 0; s < n; s++) {
        /* Sample time in tenths of a bit, a straight slope between bits */
        size_t t = s * 6;
        size_t b = t / 10;
        int f = (int) (t % 10);
        int a = bits[b] ? 6000 : -6000;
        int c = b + 1 < bits.size() ? (bits[b + 1] ? 6000 : -6000) : a;

        wave.push_back((int16_t) ((a * (10 - f) + c * f) / 10));
    }
    for (size_t s = 0; s + 160 <= wave.size(); s += 160) {
        now_ms += 20;
        dv_link_rx(wave.data() + s, 160, st);
        if (strcmp(st->dstar_my, my) == 0)
            return (long) (now_ms - start);
        /* Never a wrong callsign */
        REQUIRE(st->dstar_my[0] == '\0');
    }
    return -1;
}

static void begin(rtxStatus_t *st, uint32_t s)
{
    seed = s;
    memset(st, 0, sizeof(*st));
    dv_config_defaults(&st->dv, "F4XYZ");
    now_ms += 10000;
    dv_link_reset(DV_KIND_DSTAR, 4800);
}

TEST_CASE("D-STAR callsign of a call joined late", "[dstar][rx]")
{
    dstar_header_t h = header("F4ABC   ");
    uint8_t raw[41];
    std::vector<uint8_t> bits;
    rtxStatus_t st;

    dstar_header_pack(&h, raw);
    begin(&st, 1);
    call_bits(bits, raw, 6, 0);
    long ms = listen(bits, &st, "F4ABC");

    INFO("callsign after " << ms << " ms");
    REQUIRE(ms > 0);
    REQUIRE(ms < 1400);
    REQUIRE(strcmp(st.dstar_sfx, "ID52") == 0);
    REQUIRE(strcmp(st.dstar_rpt1, "F4ALT  B") == 0);
}

TEST_CASE("D-STAR late callsign, header flags touched after the CRC",
          "[dstar][rx]")
{
    dstar_header_t h = header("F4ABC   ");
    uint8_t raw[41];
    std::vector<uint8_t> bits;
    rtxStatus_t st;

    /* MMDVMHost clears these before it checks the CRC. */
    dstar_header_pack(&h, raw);
    raw[0] |= 0x01;
    raw[1] = 0x20;
    raw[30] |= 0x80;
    begin(&st, 2);
    call_bits(bits, raw, 6, 0);
    REQUIRE(listen(bits, &st, "F4ABC") > 0);
}

TEST_CASE("D-STAR late callsign with bit errors", "[dstar][rx]")
{
    dstar_header_t h = header("F4ABC   ");
    uint8_t raw[41];

    dstar_header_pack(&h, raw);
    for (unsigned ber : { 50u, 100u, 200u }) {
        unsigned got = 0;
        long total = 0;

        for (unsigned call = 0; call < 40; call++) {
            std::vector<uint8_t> bits;
            rtxStatus_t st;

            begin(&st, 1000 * ber + call);
            /* 24 superframes: 10 s */
            call_bits(bits, raw, 24, ber);
            long ms = listen(bits, &st, "F4ABC");

            if (ms > 0) {
                got++;
                total += ms;
            }
        }
        WARN("BER " << ber / 100.0 << " %: " << got << "/40 calls, mean "
                    << (got ? total / (long) got : 0) << " ms");
        CHECK(got >= 38);
    }
}

TEST_CASE("D-STAR late callsign is the new caller's", "[dstar][rx]")
{
    dstar_header_t a = header("F4ABC   ");
    dstar_header_t b = header("F1ZWS   ");
    uint8_t raw[41];
    std::vector<uint8_t> first;
    std::vector<uint8_t> second;
    rtxStatus_t st;

    /* The first call is lost before its header came whole. */
    begin(&st, 7);
    dstar_header_pack(&a, raw);
    call_bits(first, raw, 6, 800);
    listen(first, &st, "F4ABC");
    now_ms += 1000;
    dstar_header_pack(&b, raw);
    call_bits(second, raw, 24, 100);
    std::vector<int16_t> gap(160, 0);
    dv_link_rx(gap.data(), gap.size(), &st);
    REQUIRE(st.dstar_my[0] == '\0');
    REQUIRE(listen(second, &st, "F1ZWS") > 0);
}
