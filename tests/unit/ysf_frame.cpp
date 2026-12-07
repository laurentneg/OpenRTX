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
