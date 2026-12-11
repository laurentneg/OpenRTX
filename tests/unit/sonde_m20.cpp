/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * M20 decoder and serial frame. The frame and the first checks come from
 * the host tests of the UV-K1/K5 v3 Sonde M20 overlay
 * (App/apps/sondem20/test/host_decm20.c, Apache-2.0); the soft path is
 * fed here at 48 kHz, as the C62 receives.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
#include "protocols/sonde/decm20.h"
#include "protocols/sonde/sonde_frame.h"
}

static uint16_t mk_check(const uint8_t *msg, uint8_t len)
{
    uint16_t c = 0;
    for (uint8_t i = 0; i < len; i++) {
        uint8_t b = msg[i];
        b = (uint8_t)((b >> 1) | (b << 7));
        b ^= (uint8_t)((b >> 2) & 0xFFu);
        uint8_t t6 = (uint8_t)((c ^ (c >> 2) ^ (c >> 4)) & 1u);
        uint8_t t7 = (uint8_t)(((c >> 1) ^ (c >> 3) ^ (c >> 5)) & 1u);
        uint8_t t = (uint8_t)((c & 0x3Fu) | (t6 << 6) | (t7 << 7));
        uint8_t s = (uint8_t)((c >> 7) & 0xFFu);
        s ^= (uint8_t)((s >> 2) & 0xFFu);
        c = (uint16_t)(((c & 0xFFu) << 8) | (uint8_t)(b ^ t ^ s));
    }
    return c;
}

static void seal(uint8_t *f)
{
    uint16_t cs = mk_check(f, 0x44);
    f[0x44] = (uint8_t)(cs >> 8);
    f[0x45] = (uint8_t)(cs & 0xFF);
}

static void put_be32(uint8_t *p, int32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void build_frame(uint8_t *f)
{
    memset(f, 0, M20_FRAME_LEN);
    f[0] = 0x45;
    f[1] = 0x20;
    f[0x04] = 0x09;
    f[0x05] = 0x05;
    f[0x08] = 0x01;
    f[0x09] = 0xD4;
    f[0x0A] = 0xC0;                               /* 120000 cm */
    f[0x0B] = 0x03;
    f[0x0C] = 0x20;                               /*  800 cm/s east */
    f[0x0D] = 0xFE;
    f[0x0E] = 0xD4;                               /* -300 cm/s north */
    f[0x18] = 0x02;
    f[0x19] = 0x08;                               /*  520 cm/s up */
    uint32_t sn24 = ((uint32_t)1234 << 10) | 29u; /* "206-1-01234" */
    f[0x12] = (uint8_t)sn24;
    f[0x13] = (uint8_t)(sn24 >> 8);
    f[0x14] = (uint8_t)(sn24 >> 16);
    f[0x15] = 7;
    f[0x02] = 0x30;
    f[0x03] = 0x75; /* humidity 45 % */
    f[0x2F] = 0x85;
    f[0x30] = 0x7E;
    f[0x06] = 0xBF;
    f[0x07] = 0x01;
    put_be32(f + 0x1C, 48800000); /* 48.8 N */
    put_be32(f + 0x20, 2300000);  /*  2.3 E */
    f[0x43] = 7;
    seal(f);
}

static bool parse(const uint8_t *f, sonde_info_t *out)
{
    decm20_t d;

    decm20_init(&d);
    memcpy(d.frm, f, M20_FRAME_LEN);
    d.state = 2;
    memset(out, 0, sizeof(*out));
    return decm20_parse(&d, out);
}

/* The chips of a whole transmission: rawheader then the frame body. */
static std::vector<uint8_t> chips_of(const uint8_t *f)
{
    std::vector<uint8_t> c;
    for (int i = 0; i < 64; i++)
        c.push_back((uint8_t)(i & 1));
    for (int i = 0; i < 32; i++)
        c.push_back((uint8_t)((0x99994C99u >> (31 - i)) & 1u));
    uint8_t prev = 0;
    unsigned nb = (f[0] + 1u) * 8u;
    for (unsigned bi = 0; bi < nb; bi++) {
        uint8_t bit = (uint8_t)((f[bi >> 3] >> (7 - (bi & 7))) & 1u);
        uint8_t man = bit ? prev : (uint8_t)(1u ^ prev);
        c.push_back(man ? 0 : 1);
        c.push_back(man ? 1 : 0);
        prev = man;
    }
    for (int i = 0; i < 32; i++)
        c.push_back((uint8_t)(i & 1));
    return c;
}

/*
 * Sample the chips at 48 kHz: chip rate, level, polarity, DC, an audio
 * low-pass (one pole) and noise. Returns true when a frame parsed.
 */
static bool run(const uint8_t *f, double chip_rate, double amp, bool inv,
                double dc, double lp_hz, double noise, sonde_info_t *out)
{
    std::vector<uint8_t> c = chips_of(f);
    decm20_t d;
    double y = 0;
    double a = 1.0 - std::exp(-2.0 * M_PI * lp_hz / 48000.0);
    unsigned seed = 12345;

    decm20_init(&d);
    size_t n = (size_t)(c.size() * 48000.0 / chip_rate);
    for (size_t i = 0; i < n; i++) {
        size_t k = (size_t)(i * chip_rate / 48000.0);
        double x = (c[k] ^ (inv ? 1 : 0)) ? amp : -amp;
        y += a * (x - y);
        seed = seed * 1103515245u + 12345u;
        double nz = noise * (((seed >> 8) & 0xFFFF) / 32768.0 - 1.0);
        int32_t s = (int32_t)std::lround(y + dc + nz);
        if (s > 32767)
            s = 32767;
        if (s < -32768)
            s = -32768;
        /* As the C62 feeds it: 12 bits, centred. */
        if (decm20_push(&d, (uint16_t)((s >> 4) + 2048))) {
            memset(out, 0, sizeof(*out));
            if (decm20_parse(&d, out))
                return true;
            decm20_rearm(&d);
        }
    }
    return false;
}

TEST_CASE("M20 frame fields", "[sonde][m20]")
{
    uint8_t f[M20_FRAME_LEN];
    sonde_info_t out;

    build_frame(f);
    REQUIRE(parse(f, &out));
    REQUIRE(strcmp(out.id, "206-1-01234") == 0);
    REQUIRE(out.alt_m == 1200);
    REQUIRE(out.latS == 17568000);
    REQUIRE(out.lonS == 828000);
    REQUIRE((out.flags & SONDE_HAS_VEL) != 0);
    REQUIRE(out.vs_dm == 52);
    REQUIRE(out.hs_ms == 9);
    REQUIRE(sonde_heading(&out) == 111);
    REQUIRE(out.rhQ11 == 13601);
    decm20_sensors(&out);
    REQUIRE((out.flags & SONDE_HAS_TEMP) != 0);
    REQUIRE(out.rh == 45);

    f[0x10] ^= 1; /* a bit wrong: the CRC fails */
    REQUIRE_FALSE(parse(f, &out));
}

TEST_CASE("M20 before the GPS fix: no position, no velocity", "[sonde][m20]")
{
    uint8_t f[M20_FRAME_LEN];
    sonde_info_t out;

    build_frame(f);
    memset(f + 0x1C, 0, 8);
    seal(f);
    REQUIRE(parse(f, &out));
    REQUIRE((out.flags & (SONDE_HAS_POS | SONDE_HAS_VEL)) == 0);
}

TEST_CASE("M20 serial frame as the UV-K5 sends it", "[sonde][m20]")
{
    uint8_t f[M20_FRAME_LEN];
    uint8_t p[SONDE_FRAME_LEN];
    sonde_info_t out;

    build_frame(f);
    REQUIRE(parse(f, &out));
    sonde_frame_build(&out, p);
    REQUIRE(p[0] == 0xAA);
    REQUIRE(p[1] == 0x55);
    REQUIRE(p[2] == 0x08);
    REQUIRE(memcmp(p + 3, "206-1-01234", 12) == 0);
    /* 17568000 = 0x010C1100, little-endian */
    REQUIRE(p[15] == 0x00);
    REQUIRE(p[16] == 0x11);
    REQUIRE(p[17] == 0x0C);
    REQUIRE(p[18] == 0x01);
    REQUIRE(p[23] == 0xB0); /* 1200 = 0x04B0 */
    REQUIRE(p[24] == 0x04);
    REQUIRE(p[27] == 0x01);
    uint8_t x = 0;
    for (int i = 2; i < 28; i++)
        x ^= p[i];
    REQUIRE(p[28] == x);
    /* The same bytes as the UV-K5 builder: 0x08, the 24 bytes, source. */
    uint8_t k5 = 0x08;
    const uint8_t *s = (const uint8_t *)&out;
    for (int i = 0; i < 24; i++)
        k5 ^= s[i];
    REQUIRE(p[28] == (uint8_t)(k5 ^ 0x01));
    REQUIRE(memcmp(p + 3, s, 24) == 0);
}

TEST_CASE("M20 decoded from 48 kHz audio", "[sonde][m20]")
{
    uint8_t f[M20_FRAME_LEN];
    sonde_info_t out;

    build_frame(f);
    SECTION("clean, nominal rate")
    {
        REQUIRE(run(f, 9600.0, 8000, false, 0, 20000, 0, &out));
        REQUIRE(strcmp(out.id, "206-1-01234") == 0);
    }
    SECTION("inverted audio")
    {
        REQUIRE(run(f, 9600.0, 8000, true, 0, 20000, 0, &out));
    }
    SECTION("real sonde rate, DC offset, 10 kHz audio, noise")
    {
        REQUIRE(run(f, 9620.0, 6000, false, -3000, 10000, 2000, &out));
        REQUIRE(out.alt_m == 1200);
    }
    SECTION("slow chips, weak level")
    {
        REQUIRE(run(f, 9580.0, 1500, true, 1000, 12000, 300, &out));
    }
}
