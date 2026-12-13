/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * AFSK 1200 modem and KISS framing of the KISS TNC app: KISS both ways,
 * the FCS, and frames through the modulator, a model of the C62 receive
 * path (48 kHz, averaged down to 9.6 kHz, 12-bit scale), and the
 * demodulator.
 */

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstring>
#include <random>
#include <vector>

extern "C" {
#include "protocols/aprs/afsk1200.h"
#include "protocols/aprs/kiss.h"
}

typedef std::vector<uint8_t> bytes;

static bytes ax25(const char *dst, const char *src, const bytes &info)
{
    bytes f;
    for (int i = 0; i < 6; i++)
        f.push_back((uint8_t)((i < (int)strlen(dst) ? dst[i] : ' ') << 1));
    f.push_back(0x60);
    for (int i = 0; i < 6; i++)
        f.push_back((uint8_t)((i < (int)strlen(src) ? src[i] : ' ') << 1));
    f.push_back(0x61);
    f.push_back(0x03);
    f.push_back(0xF0);
    f.insert(f.end(), info.begin(), info.end());
    return f;
}

static bytes text(const char *s)
{
    return bytes(s, s + strlen(s));
}

struct Rx {
    std::vector<bytes> got;
};

static void on_frame(const uint8_t *f, uint16_t n, void *ctx)
{
    static_cast<Rx *>(ctx)->got.push_back(bytes(f, f + n));
}

/* Burst samples at 48 kHz. */
static std::vector<int16_t> modulate(const bytes &f, uint8_t flags, int16_t amp)
{
    static afsk_mod_t m;
    std::vector<int16_t> out;
    int16_t buf[960];
    size_t n;

    REQUIRE(afsk_mod_start(&m, f.data(), (uint16_t)f.size(), flags, amp));
    while ((n = afsk_mod_fill(&m, buf, 960)) > 0)
        out.insert(out.end(), buf, buf + n);
    return out;
}

/*
 * The receive side: optional first-order pre-emphasis (a transmitter
 * through its voice path, 2200 Hz louder) and noise at 48 kHz, then five
 * samples averaged and scaled as rtx/kiss_tnc.c does.
 */
static void demodulate(afsk_demod_t *d, const std::vector<int16_t> &s,
                       double noise, bool emph, uint32_t *ms)
{
    std::mt19937 rng(7);
    std::normal_distribution<double> g(0.0, noise > 0 ? noise : 1e-9);
    double prev = 0;
    int32_t acc = 0;
    int k = 0;

    for (size_t i = 0; i < s.size(); i++) {
        double v = s[i];
        if (emph) {
            double e = v + 6.0 * (v - prev); /* +6 dB/oct above ~1.2 kHz */
            prev = v;
            v = e / 4.0;
        }
        v += g(rng);
        if (v > 32767)
            v = 32767;
        if (v < -32768)
            v = -32768;
        acc += (int32_t)v;
        if (++k == 5) {
            afsk_demod_push(d, (acc / 5) >> 4, *ms);
            acc = 0;
            k = 0;
        }
        if (i % 48 == 47)
            (*ms)++;
    }
}

static std::vector<int16_t> silence(size_t n)
{
    return std::vector<int16_t>(n, 0);
}

TEST_CASE("AX.25 FCS is CRC-16/X.25", "[aprs][afsk]")
{
    const uint8_t s[] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    REQUIRE(ax25_fcs(s, 9) == 0x906E);
}

TEST_CASE("KISS encodes and parses data frames", "[aprs][kiss]")
{
    bytes f = ax25("APZK1", "F4ABC", { '>', 0xC0, 0xDB, 'x', 0xC0 });
    uint8_t out[2 * AX25_FRAME_MAX + 3];
    size_t n = kiss_encode(f.data(), (uint16_t)f.size(), out, sizeof(out));
    static kiss_rx_t k;

    REQUIRE(n == f.size() + 3 + 3);
    REQUIRE(out[0] == KISS_FEND);
    REQUIRE(out[1] == 0);
    REQUIRE(out[n - 1] == KISS_FEND);
    for (size_t i = 1; i < n - 1; i++)
        REQUIRE(out[i] != KISS_FEND);

    kiss_init(&k);
    bool ready = false;
    for (size_t i = 0; i < n; i++)
        ready |= kiss_byte(&k, out[i]);
    REQUIRE(ready);
    REQUIRE(bytes(kiss_frame(&k), kiss_frame(&k) + kiss_frame_len(&k)) == f);

    /* A second frame while the first waits is dropped. */
    for (size_t i = 0; i < n; i++)
        REQUIRE_FALSE(kiss_byte(&k, out[i]));
    kiss_done(&k);
    ready = false;
    for (size_t i = 0; i < n; i++)
        ready |= kiss_byte(&k, out[i]);
    REQUIRE(ready);
}

TEST_CASE("KISS TXDELAY and P, short frames and line errors", "[aprs][kiss]")
{
    static kiss_rx_t k;
    const uint8_t txd[] = { KISS_FEND, 0x01, 30, KISS_FEND };
    const uint8_t p[] = { KISS_FEND, 0x02, 255, KISS_FEND };
    const uint8_t shortf[] = { KISS_FEND, 0x00, 1, 2, 3, KISS_FEND };

    kiss_init(&k);
    REQUIRE(k.flags == KISS_TXDELAY_DEF);
    REQUIRE(k.persist == KISS_P_DEF);
    for (uint8_t b : txd)
        kiss_byte(&k, b);
    REQUIRE(k.flags == 45);
    for (uint8_t b : p)
        kiss_byte(&k, b);
    REQUIRE(k.persist == 255);
    for (uint8_t b : shortf)
        REQUIRE_FALSE(kiss_byte(&k, b));

    /* Bytes up to a line error are dropped with their frame. */
    bytes f = ax25("APZK1", "F4ABC", text(">x"));
    uint8_t out[64];
    size_t n = kiss_encode(f.data(), (uint16_t)f.size(), out, sizeof(out));
    for (size_t i = 0; i < 8; i++)
        kiss_byte(&k, out[i]);
    kiss_abort(&k);
    bool ready = false;
    for (size_t i = 8; i < n; i++)
        ready |= kiss_byte(&k, out[i]);
    REQUIRE_FALSE(ready);
    for (size_t i = 0; i < n; i++)
        ready |= kiss_byte(&k, out[i]);
    REQUIRE(ready);
}

TEST_CASE("AFSK burst length and tones", "[aprs][afsk]")
{
    bytes f = ax25("APZK1", "F4ABC", text(">test"));
    auto s = modulate(f, 40, 20000);
    static afsk_mod_t m;

    REQUIRE(afsk_mod_start(&m, f.data(), (uint16_t)f.size(), 40, 20000));
    REQUIRE(s.size() == (size_t)m.nbits * 40);
    /* 40 flags, the frame and FCS (stuffed), 3 flags */
    REQUIRE(m.nbits >= (40 + 3) * 8 + (f.size() + 2) * 8);
    int peak = 0;
    for (int16_t v : s)
        peak = std::max(peak, std::abs((int)v));
    REQUIRE(peak <= 20000);
    REQUIRE(peak >= 19900);
    /* Phase continuous: no jump between samples, tone switches included
     * (2200 Hz at 48 kHz moves 2 pi 2200 / 48000 a sample, plus one step of
     * the 256-entry sine table). */
    for (size_t i = 1; i < s.size(); i++)
        REQUIRE(std::abs(s[i] - s[i - 1]) <= 20000 * (0.288 + 0.025) + 2);
}

TEST_CASE("AFSK frames through the receive model", "[aprs][afsk]")
{
    std::vector<bytes> sent = {
        ax25("APRS", "F4ABC", text("!4848.00N/00220.00E-PHG2360/test")),
        ax25("APZK1", "F4XYZ", text(":F4ABC    :hello{01")),
        ax25("APRS", "F1AAA", bytes(200, 0x7E)),
        ax25("APRS", "F1BBB", { '>', 0xC0, 0xDB, 0xFF, 0xFF, 0x00 }),
    };
    struct Case {
        int16_t amp;
        double noise;
        bool emph;
    } cases[] = {
        { 23000, 0, false },   { 23000, 3000, false }, { 4000, 600, false },
        { 23000, 2000, true }, { 12000, 0, true },
    };

    for (const Case &c : cases) {
        static afsk_demod_t d;
        Rx rx;
        uint32_t ms = 0;

        afsk_demod_init(&d, on_frame, &rx);
        demodulate(&d, silence(4800), c.noise, c.emph, &ms);
        for (const bytes &f : sent) {
            demodulate(&d, modulate(f, 40, c.amp), c.noise, c.emph, &ms);
            demodulate(&d, silence(9600), c.noise, c.emph, &ms);
        }
        INFO("amp " << c.amp << " noise " << c.noise << " emph " << c.emph);
        REQUIRE(rx.got == sent);
    }
}

TEST_CASE("AFSK bad FCS is dropped, busy inside a frame", "[aprs][afsk]")
{
    bytes f = ax25("APRS", "F4ABC", text(">status"));
    static afsk_demod_t d;
    static afsk_mod_t m;
    Rx rx;
    uint32_t ms = 0;
    std::vector<int16_t> s;
    int16_t buf[960];
    size_t n;

    REQUIRE(afsk_mod_start(&m, f.data(), (uint16_t)f.size(), 40, 20000));
    /* Flip one frame bit after the flags. */
    m.bits[(40 * 8 + 30) / 8] ^= 0x10;
    while ((n = afsk_mod_fill(&m, buf, 960)) > 0)
        s.insert(s.end(), buf, buf + n);

    afsk_demod_init(&d, on_frame, &rx);
    demodulate(&d, silence(4800), 0, false, &ms);
    REQUIRE_FALSE(afsk_demod_busy(&d));
    std::vector<int16_t> head(s.begin(), s.begin() + 40 * 8 * 30);
    demodulate(&d, head, 0, false, &ms);
    REQUIRE(afsk_demod_busy(&d));
    std::vector<int16_t> rest(s.begin() + 40 * 8 * 30, s.end());
    demodulate(&d, rest, 0, false, &ms);
    demodulate(&d, silence(9600), 0, false, &ms);
    REQUIRE(rx.got.empty());
}

/* An AX.25 address: callsign shifted left, SSID byte 0x60 | ssid << 1. */
static void addr(bytes &f, const char *call, unsigned ssid, bool last,
                 bool cbit)
{
    for (int i = 0; i < 6; i++)
        f.push_back((uint8_t)((i < (int)strlen(call) ? call[i] : ' ') << 1));
    f.push_back((uint8_t)(0x60u | (cbit ? 0x80u : 0u) | (ssid << 1)
                          | (last ? 1u : 0u)));
}

/*
 * A position as APRSdroid sends it over a KISS TNC: APDR16 destination
 * (command bit set), source with its SSID, WIDE1-1,WIDE2-1 path, UI,
 * PID F0, and KISS framing with a leading FEND.
 */
static bytes aprsdroid_frame(void)
{
    bytes f;
    const char *info = "=4851.10N/00221.30E$APRSdroid Android";

    addr(f, "APDR16", 0, false, true);
    addr(f, "F4ABC", 9, false, false);
    addr(f, "WIDE1", 1, false, false);
    addr(f, "WIDE2", 1, true, false);
    f.push_back(0x03);
    f.push_back(0xF0);
    f.insert(f.end(), info, info + strlen(info));
    return f;
}

TEST_CASE("A frame from APRSdroid with a WIDE1-1,WIDE2-1 path goes out",
          "[aprs][kiss]")
{
    static kiss_rx_t k;
    static afsk_mod_t m;
    bytes f = aprsdroid_frame();
    uint8_t enc[2 * AX25_FRAME_MAX + 3];
    size_t n = kiss_encode(f.data(), (uint16_t)f.size(), enc, sizeof(enc));
    bool got = false;

    REQUIRE(n > 0);
    kiss_init(&k);
    /* APRSdroid opens with FEND, sends TXDELAY and P first at times. */
    const uint8_t setup[] = { KISS_FEND, 0x01, 30, KISS_FEND,
                              0x02, 63, KISS_FEND };
    for (uint8_t b : setup)
        kiss_byte(&k, b);
    for (size_t i = 0; i < n; i++)
        got = kiss_byte(&k, enc[i]) || got;
    REQUIRE(got);
    REQUIRE(kiss_frame_len(&k) == f.size());
    REQUIRE(memcmp(kiss_frame(&k), f.data(), f.size()) == 0);
    REQUIRE(ax25_tx_sane(kiss_frame(&k), kiss_frame_len(&k)));
    REQUIRE(afsk_mod_start(&m, kiss_frame(&k), kiss_frame_len(&k), k.flags,
                           20000));
}

TEST_CASE("AX.25 check before transmitting a host frame", "[aprs][kiss]")
{
    bytes f = aprsdroid_frame();

    SECTION("lowercase or odd characters still go out")
    {
        bytes g;
        addr(g, "apdr16", 0, false, true);
        addr(g, "f4abc-", 15, true, false);
        g.push_back(0x03);
        g.push_back(0xF0);
        g.push_back('>');
        REQUIRE(ax25_tx_sane(g.data(), (uint16_t)g.size()));
    }
    SECTION("eight digipeaters go out, no address end does not")
    {
        bytes g;
        addr(g, "APRS", 0, false, true);
        addr(g, "F4ABC", 0, false, false);
        for (int i = 0; i < 8; i++)
            addr(g, "WIDE", 1, i == 7, false);
        g.push_back(0x03);
        g.push_back(0xF0);
        REQUIRE(ax25_tx_sane(g.data(), (uint16_t)g.size()));
        g[7 * 10 - 1] &= 0xFE;
        REQUIRE_FALSE(ax25_tx_sane(g.data(), (uint16_t)g.size()));
    }
    SECTION("an address end in the destination, or no control byte")
    {
        bytes g = f;
        g[6] |= 1u;
        REQUIRE_FALSE(ax25_tx_sane(g.data(), (uint16_t)g.size()));
        bytes h(f.begin(), f.begin() + 28);
        REQUIRE_FALSE(ax25_tx_sane(h.data(), (uint16_t)h.size()));
    }
    SECTION("noise: an odd byte inside an address")
    {
        bytes g = f;
        g[2] |= 1u;
        REQUIRE_FALSE(ax25_tx_sane(g.data(), (uint16_t)g.size()));
    }
}
