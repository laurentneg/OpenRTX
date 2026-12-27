/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>
#include <cstring>
#include "core/key_actions.h"

TEST_CASE("Settings saved before the shortcuts have none", "[key_actions]")
{
    settings_t s;

    memset(&s, 0, sizeof(s));
    for (uint8_t d = 0; d < 12; d++)
        REQUIRE(key_action_get(&s, d) == KEY_ACT_NONE);
}

TEST_CASE("Each key keeps its own action", "[key_actions]")
{
    settings_t s;

    memset(&s, 0, sizeof(s));
    for (uint8_t n = 0; n < KEY_ACT_KEYS; n++)
        key_action_set(&s, key_action_digit(n), (keyAction_t)(n + 8));
    for (uint8_t n = 0; n < KEY_ACT_KEYS; n++)
        REQUIRE(key_action_get(&s, key_action_digit(n)) == n + 8);

    key_action_set(&s, 4, KEY_ACT_NONE);
    REQUIRE(key_action_get(&s, 3) == 10);
    REQUIRE(key_action_get(&s, 4) == KEY_ACT_NONE);
    REQUIRE(key_action_get(&s, 6) == 12);
}

TEST_CASE("5 and 0 cannot be set", "[key_actions]")
{
    settings_t s;
    settings_t was;

    memset(&s, 0, sizeof(s));
    was = s;
    key_action_set(&s, 5, KEY_ACT_POWER);
    key_action_set(&s, 0, KEY_ACT_POWER);
    REQUIRE(memcmp(&s, &was, sizeof(s)) == 0);
    for (uint8_t n = 0; n < KEY_ACT_KEYS; n++)
        REQUIRE(key_action_digit(n) != 5);
}

TEST_CASE("An unknown action reads as none", "[key_actions]")
{
    settings_t s;

    memset(&s, 0xFF, sizeof(s));
    REQUIRE(key_action_get(&s, 9) == KEY_ACT_NONE);
}

TEST_CASE("The list wraps both ways", "[key_actions]")
{
    REQUIRE(key_action_step(KEY_ACT_NONE, -1) == KEY_ACT_COUNT - 1);
    REQUIRE(key_action_step((keyAction_t)(KEY_ACT_COUNT - 1), 2) == 1);
}
