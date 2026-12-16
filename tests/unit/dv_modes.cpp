/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include <stdint.h>

extern "C" {
#include "core/dv_config.h"
#include "protocols/DPMR/dpmr.h"
#include "protocols/DSTAR/dstar.h"
#include "protocols/NXDN/nxdn.h"
#include "protocols/dv/fsk4.h"
#include "protocols/dv/gmsk.h"
#include "rtx/dv_link.h"
}

static void fill_call(char *dst, const char *text)
{
    size_t i;

    for (i = 0; i < 8; i++)
        dst[i] = ' ';
    for (i = 0; text[i] != '\0' && i < 8; i++)
        dst[i] = text[i];
}

TEST_CASE("D-STAR header round trip", "[dstar]")
{
    dstar_header_t hdr;
    dstar_header_t out;
    uint8_t bits[DSTAR_HDR_BITS];

    memset(&hdr, 0, sizeof(hdr));
    hdr.flags[0] = 0x40;
    fill_call(hdr.rpt2, "DIRECT");
    fill_call(hdr.rpt1, "DIRECT");
    fill_call(hdr.ur, "CQCQCQ");
    fill_call(hdr.my, "F4ABC");
    memcpy(hdr.sfx, "1234", 4);

    REQUIRE(dstar_header_encode(&hdr, bits) == 0);
    REQUIRE(dstar_header_decode(bits, &out) == 0);
    REQUIRE(memcmp(hdr.my, out.my, 8) == 0);
    REQUIRE(memcmp(hdr.ur, out.ur, 8) == 0);
    REQUIRE(memcmp(hdr.rpt1, out.rpt1, 8) == 0);
    REQUIRE(memcmp(hdr.rpt2, out.rpt2, 8) == 0);
    REQUIRE(memcmp(hdr.sfx, out.sfx, 4) == 0);
    REQUIRE(out.flags[0] == hdr.flags[0]);
}

TEST_CASE("D-STAR slow data round trip", "[dstar]")
{
    uint8_t frames[10][3];
    char msg[20];
    char out[20];

    memset(msg, ' ', sizeof(msg));
    memcpy(msg, "OPENRTX C62", 11);
    dstar_slow_encode(msg, frames);
    REQUIRE(dstar_slow_decode(frames, out) == 0);
    REQUIRE(memcmp(msg, out, 20) == 0);
}

TEST_CASE("GMSK bit loop", "[gmsk]")
{
    uint8_t bits[40];
    uint8_t got[40];
    int16_t wave[GMSK_RATE];
    size_t i;
    size_t n;

    for (i = 0; i < 40; i++)
        bits[i] = (uint8_t) ((i * 3) & 1);
    n = gmsk_mod(bits, 40, wave, sizeof(wave) / sizeof(wave[0]));
    REQUIRE(n == gmsk_samples(40));
    REQUIRE(gmsk_demod(wave, n, got, 40) == 40);
    REQUIRE(memcmp(bits, got, 40) == 0);
}

static void nxdn_once(int rate)
{
    nxdn_frame_t frame;
    nxdn_frame_t out;
    uint8_t packed[48];
    uint8_t back[48];
    uint8_t dibits[192];
    uint8_t got[192];
    int16_t wave[4096];
    int sps = fsk4_sps(rate);
    size_t n;
    unsigned i;

    REQUIRE(sps > 0);
    memset(&frame, 0, sizeof(frame));
    frame.rfct = NXDN_RFCT_RTCH;
    frame.fct = 1;
    frame.ran = 0x15;
    frame.structure = 0;
    frame.payload[0] = 0xab;
    frame.payload[1] = 0xcd;
    for (i = 0; i < sizeof(frame.voice); i++)
        frame.voice[i] = (uint8_t) (0x30 + i);

    REQUIRE(nxdn_frame_encode(&frame, packed) == 0);
    REQUIRE(nxdn_frame_decode(packed, &out) == 0);
    REQUIRE(out.rfct == frame.rfct);
    REQUIRE(out.fct == frame.fct);
    REQUIRE(out.ran == frame.ran);
    REQUIRE(out.structure == frame.structure);
    REQUIRE(out.payload[0] == frame.payload[0]);
    REQUIRE(out.payload[1] == frame.payload[1]);
    REQUIRE(memcmp(out.voice, frame.voice, sizeof(frame.voice)) == 0);

    nxdn_bits_to_dibits(packed, dibits);
    n = fsk4_mod(dibits, 192, rate, wave, sizeof(wave) / sizeof(wave[0]));
    REQUIRE(n == 192u * (size_t) sps);
    REQUIRE(fsk4_demod(wave, n, rate, got, 192) == 192);
    REQUIRE(memcmp(dibits, got, 192) == 0);
    nxdn_dibits_to_bits(got, back);
    REQUIRE(nxdn_frame_decode(back, &out) == 0);
    REQUIRE(out.ran == 0x15);
    REQUIRE(memcmp(out.voice, frame.voice, sizeof(frame.voice)) == 0);
}

TEST_CASE("NXDN CRC and LICH at both rates", "[nxdn]")
{
    nxdn_once(2400);
    nxdn_once(4800);
}

TEST_CASE("dPMR header through 4FSK", "[dpmr]")
{
    dpmr_frame_t frame;
    dpmr_frame_t out;
    uint8_t packed[24];
    uint8_t back[24];
    uint8_t dibits[96];
    uint8_t got[96];
    int16_t wave[2048];
    size_t n;

    memset(&frame, 0, sizeof(frame));
    frame.called = 0x123456;
    frame.own = 0xabcde;
    frame.voice[0] = 0x5a;
    frame.voice[8] = 0xa5;

    REQUIRE(dpmr_frame_encode(&frame, packed) == 0);
    REQUIRE(dpmr_frame_decode(packed, &out) == 0);
    REQUIRE(out.called == frame.called);
    REQUIRE(out.own == frame.own);
    REQUIRE(memcmp(out.voice, frame.voice, sizeof(frame.voice)) == 0);

    dpmr_bits_to_dibits(packed, dibits);
    n = fsk4_mod(dibits, 96, 2400, wave, sizeof(wave) / sizeof(wave[0]));
    REQUIRE(n == 96u * 20u);
    REQUIRE(fsk4_demod(wave, n, 2400, got, 96) == 96);
    dpmr_dibits_to_bits(got, back);
    REQUIRE(dpmr_frame_decode(back, &out) == 0);
    REQUIRE(out.called == 0x123456);
    REQUIRE(out.own == 0xabcde);
}

TEST_CASE("D-STAR header through the link without a vocoder", "[dstar]")
{
    rtxStatus_t status;
    int16_t wave[8192];
    size_t n;

    memset(&status, 0, sizeof(status));
    dv_config_defaults(&status.dv, "F4ABC");
    dv_link_reset(DV_KIND_DSTAR, 4800);
    n = dv_link_tx(NULL, wave, 8192, &status);
    REQUIRE(n > 1000);
    REQUIRE(n <= 8192);
    /*
     * The header's last bit centres fall in the samples that follow
     * it on the air. Flush the filter so this buffer contains them.
     */
    {
        uint8_t tail[8] = { 0, 1, 0, 1, 0, 1, 0, 1 };
        size_t extra = gmsk_tx(tail, 8, wave + n,
                               (sizeof(wave) / sizeof(wave[0])) - n);

        REQUIRE(extra > 0);
        n += extra;
    }

    dv_link_reset(DV_KIND_DSTAR, 4800);
    dv_link_rx(wave, n, &status);
    REQUIRE(status.dv_synced == 1);
    REQUIRE(std::strcmp(status.dv_rx, "F4ABC > CQCQCQ") == 0);
}

TEST_CASE("D-STAR end sync leaves the transmitter whole", "[dstar]")
{
    static const uint8_t eot[6] = { 0x55, 0x55, 0x55, 0x55, 0xc8, 0x7a };
    static int16_t wave[65536];
    static uint8_t bits[65536 / 10];
    rtxStatus_t status;
    size_t n = 0;
    size_t nb;
    size_t i;
    int calls;
    bool found = false;

    memset(&status, 0, sizeof(status));
    dv_config_defaults(&status.dv, "F4ABC");
    dv_link_reset(DV_KIND_DSTAR, 4800);
    n = dv_link_tx(NULL, wave, 8192, &status);
    REQUIRE(n > 0);
    dv_link_end();
    for (calls = 0; calls < 100 && !dv_link_finished(); calls++) {
        size_t w = dv_link_tx(NULL, wave + n, 8192, &status);

        REQUIRE(n + w + 8192 <= sizeof(wave) / sizeof(wave[0]));
        n += w;
    }
    REQUIRE(dv_link_finished());

    /* Nothing after: what was sent must hold the whole end sync */
    nb = gmsk_demod(wave, n, bits, sizeof(bits));
    REQUIRE(nb >= 48);
    for (i = 0; i + 48 <= nb && !found; i++) {
        size_t k;

        for (k = 0; k < 48; k++)
            if (bits[i + k] != ((eot[k >> 3] >> (k & 7)) & 1u))
                break;
        found = (k == 48);
    }
    REQUIRE(found);
}
