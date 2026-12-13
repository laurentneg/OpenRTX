/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <set>

extern "C" {
#include "core/mem_step.h"
}

/* Channels 1, 2, 5 and 9 (positions 0, 1, 4, 8) of 64 */
static bool used(uint16_t pos, void *ctx)
{
    const std::set<uint16_t> *s = (const std::set<uint16_t> *)ctx;

    return s->count(pos) != 0;
}

static std::set<uint16_t> chans = { 0, 1, 4, 8 };

static int32_t up(uint16_t cur)
{
    return mem_step(cur, +1, 64, used, &chans);
}

static int32_t down(uint16_t cur)
{
    return mem_step(cur, -1, 64, used, &chans);
}

TEST_CASE("Channel step skips empty slots", "[mem][step]")
{
    REQUIRE(up(0) == 1);
    REQUIRE(up(1) == 4);
    REQUIRE(up(4) == 8);
    /* Past the last one, back to the first */
    REQUIRE(up(8) == 0);
    REQUIRE(down(8) == 4);
    REQUIRE(down(4) == 1);
    REQUIRE(down(1) == 0);
    REQUIRE(down(0) == 8);
}

TEST_CASE("Channel step from an empty slot", "[mem][step]")
{
    REQUIRE(up(2) == 4);
    REQUIRE(down(2) == 1);
    REQUIRE(up(63) == 0);
    REQUIRE(down(63) == 8);
    /* A position past the end (a bank chosen since) */
    REQUIRE(up(200) == 0);
    REQUIRE(down(200) == 8);
}

TEST_CASE("Channel step with one or no channel", "[mem][step]")
{
    std::set<uint16_t> one = { 4 };
    std::set<uint16_t> none;

    REQUIRE(mem_step(4, +1, 64, used, &one) == 4);
    REQUIRE(mem_step(4, -1, 64, used, &one) == 4);
    REQUIRE(mem_step(0, +1, 64, used, &one) == 4);
    REQUIRE(mem_step(0, +1, 64, used, &none) == -1);
    REQUIRE(mem_step(0, -1, 0, used, &one) == -1);
}

TEST_CASE("Channel step in a bank of four", "[mem][step]")
{
    std::set<uint16_t> bank = { 0, 1, 2, 3 };

    REQUIRE(mem_step(3, +1, 4, used, &bank) == 0);
    REQUIRE(mem_step(0, -1, 4, used, &bank) == 3);
}
