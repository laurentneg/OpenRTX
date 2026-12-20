/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include "protocols/YSF/ysf.h"

TEST_CASE("YSF frame round trip keeps DG-ID and destination", "[ysf]")
{
    ysf_fich in;
    ysf_fich out;
    uint8_t dch[20];
    uint8_t got[20];
    uint8_t frame[YSF_FRAME_BYTES];
    unsigned len = 0;

    std::memset(&in, 0, sizeof(in));
    std::memset(dch, ' ', sizeof(dch));
    std::memcpy(dch, "ALL       ", 10);
    std::memcpy(dch + 10, "F4ABC     ", 10);
    in.fi = YSF_FI_COMMUNICATION;
    in.cm = YSF_CM_GROUP;
    in.dt = YSF_DT_VD_MODE2;
    in.ft = 7;
    in.sc = 42;

    ysf_frame_build(&in, dch, NULL, frame);
    REQUIRE(ysf_frame_decode(frame, &out, got, NULL, &len));
    REQUIRE(out.sc == 42);
    REQUIRE(out.dt == YSF_DT_VD_MODE2);
    REQUIRE(std::memcmp(got, "ALL       ", 10) == 0);
}

/*
 * DN voice block read back the way OpenWebRX's digiham does
 * (src/ysf_decoder/ysf_phase.cpp, whitening.c): dibits MSB first, 26x4
 * de-interleave, de-whitening by its own PN9 generator (seed 0x1C9),
 * tribit majority. The C62 transmitted bit 46 of the 49 inverted in
 * every block (one wrong entry in the whitening table).
 */
static void digiham_dn_read(const uint8_t air[13], uint8_t voice[7],
                            int *pad)
{
    static const uint8_t maj[8] = { 0, 0, 0, 1, 0, 1, 1, 1 };
    uint8_t wh[13] = { 0 };
    uint8_t tri[13] = { 0 };
    uint16_t wsr = 0x1c9;

    for (int k = 0; k < 104; k++) {
        int off = (k * 4) % 104 + k * 4 / 104;

        wh[k / 8] |= (uint8_t) (((air[off / 8] >> (7 - off % 8)) & 1)
                                << (7 - k % 8));
    }
    for (int i = 0; i < 104; i++) {
        int wb = wsr & 1;

        tri[i / 8] |= (uint8_t) ((wh[i / 8] & (1 << (7 - i % 8))) ^
                                 (wb << (7 - i % 8)));
        wb = ((wsr >> 4) & 1) ^ wb;
        wsr = (uint16_t) (((wsr & 0x1fe) >> 1) | (wb << 8));
    }
    std::memset(voice, 0, 7);
    for (int i = 0; i < 27; i++) {
        int t = 0;

        for (int k = 0; k < 3; k++) {
            int b = i * 3 + k;

            t = (t << 1) | ((tri[b / 8] >> (7 - b % 8)) & 1);
        }
        voice[i / 8] |= (uint8_t) (maj[t] << (7 - i % 8));
    }
    for (int k = 0; k < 22; k++) {
        int ib = k + 81;
        int ob = k + 27;

        voice[ob / 8] |= (uint8_t) (((tri[ib / 8] >> (7 - ib % 8)) & 1)
                                    << (7 - ob % 8));
    }
    *pad = tri[12] & 1;
}

TEST_CASE("YSF DN voice block reads back through digiham", "[ysf]")
{
    uint32_t r = 12345;

    for (int n = 0; n < 49 + 200; n++) {
        uint8_t parms[7] = { 0 };
        uint8_t air[13];
        uint8_t got[7];
        uint8_t back[7];
        int pad = -1;

        if (n < 49) {
            parms[n / 8] = (uint8_t) (0x80 >> (n % 8));
        } else {
            for (int i = 0; i < 7; i++) {
                r = r * 1103515245u + 12345u;
                parms[i] = (uint8_t) (r >> 16);
            }
        }
        parms[6] &= 0x80;               /* 49 bits */
        ysf_vd2_pack(parms, air);
        digiham_dn_read(air, got, &pad);
        INFO("case " << n);
        REQUIRE(std::memcmp(got, parms, 7) == 0);
        REQUIRE(pad == 0);              /* MMDVMHost: padding bit zero */
        ysf_vd2_unpack(air, back);
        REQUIRE(std::memcmp(back, parms, 7) == 0);
    }
}

TEST_CASE("YSF data type: Data FR no longer offered", "[ysf]")
{
    REQUIRE(ysf_dt_usable(YSF_DT_VD_MODE1) == YSF_DT_VD_MODE1);
    REQUIRE(ysf_dt_usable(YSF_DT_DATA_FR) == YSF_DT_VD_MODE2);
    REQUIRE(ysf_dt_usable(YSF_DT_VD_MODE2) == YSF_DT_VD_MODE2);
    REQUIRE(ysf_dt_usable(YSF_DT_VOICE_FR) == YSF_DT_VOICE_FR);
    REQUIRE(ysf_dt_usable(0x81) == YSF_DT_VD_MODE2);

    /* forward V/D1 -> DN -> VW -> V/D1, backward the other way */
    REQUIRE(ysf_dt_step(YSF_DT_VD_MODE1, 1) == YSF_DT_VD_MODE2);
    REQUIRE(ysf_dt_step(YSF_DT_VD_MODE2, 1) == YSF_DT_VOICE_FR);
    REQUIRE(ysf_dt_step(YSF_DT_VOICE_FR, 1) == YSF_DT_VD_MODE1);
    REQUIRE(ysf_dt_step(YSF_DT_VD_MODE1, -1) == YSF_DT_VOICE_FR);
    REQUIRE(ysf_dt_step(YSF_DT_VOICE_FR, -1) == YSF_DT_VD_MODE2);
    REQUIRE(ysf_dt_step(YSF_DT_VD_MODE2, -1) == YSF_DT_VD_MODE1);
    /* a stored Data FR steps as DN */
    REQUIRE(ysf_dt_step(YSF_DT_DATA_FR, 1) == YSF_DT_VOICE_FR);
    REQUIRE(ysf_dt_step(YSF_DT_DATA_FR, -1) == YSF_DT_VD_MODE1);
}
