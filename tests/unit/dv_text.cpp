/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include "core/dv_config.h"

TEST_CASE("DV text fields read the same in list and editor", "[dv][text]")
{
    char f[10];

    /* Seen on the C62: an empty C4FM Dest that edited as "hm". */
    std::memcpy(f, "\0hm\0\0\0\0\0\0\0", 10);
    REQUIRE(dv_text_clean(f, sizeof(f)));
    REQUIRE(std::memcmp(f, "          ", 10) == 0);

    std::memcpy(f, "ALL\0xyz\x01\xff ", 10);
    REQUIRE(dv_text_clean(f, sizeof(f)));
    REQUIRE(std::memcmp(f, "ALL       ", 10) == 0);

    std::memcpy(f, "F4\x07T B   ", 10);
    REQUIRE(dv_text_clean(f, sizeof(f)));
    REQUIRE(std::memcmp(f, "F4 T B    ", 10) == 0);

    /* A clean field is left as it is. */
    std::memcpy(f, "CQCQCQ  ", 8);
    REQUIRE_FALSE(dv_text_clean(f, 8));
    REQUIRE(std::memcmp(f, "CQCQCQ  ", 8) == 0);
}

TEST_CASE("DV configuration clean keeps the defaults", "[dv][text]")
{
    dvConfig_t cfg;

    dv_config_defaults(&cfg, "F4ALT");
    REQUIRE_FALSE(dv_config_clean(&cfg));
    std::memset(cfg.ysf_dest, 0, sizeof(cfg.ysf_dest));
    cfg.ysf_dest[1] = 'h';
    REQUIRE(dv_config_clean(&cfg));
    REQUIRE(std::memcmp(cfg.ysf_dest, "          ", 10) == 0);
    REQUIRE(std::memcmp(cfg.dstar_ur, "CQCQCQ  ", 8) == 0);
}
