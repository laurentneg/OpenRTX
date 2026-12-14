/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include "ui/ui_numedit.h"

TEST_CASE("Numeric entry: typed digits replace, then append",
          "[ui][numedit]")
{
    numEdit_t e;
    uint32_t v = 91;

    numEdit_begin(&e, v);
    REQUIRE(numEdit_digit(&e, &v, 1, 16777215, 10) == NUM_EDIT_OK);
    REQUIRE(v == 1);
    REQUIRE(numEdit_digit(&e, &v, 0, 16777215, 10) == NUM_EDIT_OK);
    REQUIRE(numEdit_digit(&e, &v, 2, 16777215, 10) == NUM_EDIT_OK);
    REQUIRE(numEdit_digit(&e, &v, 0, 16777215, 10) == NUM_EDIT_OK);
    REQUIRE(numEdit_digit(&e, &v, 0, 16777215, 10) == NUM_EDIT_OK);
    REQUIRE(v == 10200);
    REQUIRE(numEdit_enter(v, 1) == NUM_EDIT_OK);
}

TEST_CASE("Numeric entry: bounds and Esc", "[ui][numedit]")
{
    numEdit_t e;
    uint32_t v = 5;

    /* C4FM DG-ID, 0 to 127: 1, 2, then 8 would be 128 */
    numEdit_begin(&e, v);
    numEdit_digit(&e, &v, 1, 127, 10);
    numEdit_digit(&e, &v, 2, 127, 10);
    REQUIRE(numEdit_digit(&e, &v, 8, 127, 10) == NUM_EDIT_OVER_MAX);
    REQUIRE(v == 12);
    REQUIRE(numEdit_digit(&e, &v, 7, 127, 10) == NUM_EDIT_OK);
    REQUIRE(v == 127);
    REQUIRE(numEdit_cancel(&e) == 5);

    /* A talkgroup of 0 is refused at Enter */
    v = 7;
    numEdit_begin(&e, v);
    numEdit_digit(&e, &v, 0, 16777215, 10);
    REQUIRE(numEdit_enter(v, 1) == NUM_EDIT_UNDER_MIN);
}

TEST_CASE("Numeric entry: a step starts a new number, hex NAC",
          "[ui][numedit]")
{
    numEdit_t e;
    uint32_t v = 0;

    numEdit_begin(&e, v);
    numEdit_digit(&e, &v, 2, 0xFFF, 16);
    numEdit_digit(&e, &v, 9, 0xFFF, 16);
    numEdit_digit(&e, &v, 3, 0xFFF, 16);
    REQUIRE(v == 0x293);
    REQUIRE(numEdit_digit(&e, &v, 1, 0xFFF, 16) == NUM_EDIT_OVER_MAX);
    v = 0x294; /* Up */
    numEdit_stepped(&e);
    REQUIRE(numEdit_digit(&e, &v, 4, 0xFFF, 16) == NUM_EDIT_OK);
    REQUIRE(v == 4);
}
