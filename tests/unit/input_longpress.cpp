/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <catch2/catch_test_macros.hpp>

extern "C" {
#include "core/input.h"
#include "interfaces/delays.h"

/* Keyboard and clock of the test */
static keyboard_t fakeKeys;
static long long fakeNow;

keyboard_t kbd_getKeys()
{
    return fakeKeys;
}

long long getTick()
{
    return fakeNow;
}
}

/* Set the keys held at time t (ms) and scan once */
static bool scan(long long t, keyboard_t keys, kbd_msg_t *msg)
{
    fakeNow = t;
    fakeKeys = keys;
    return input_scanKeyboard(msg);
}

/* Time of the first long-press event of key, scanning every 10 ms */
static long long firstLongOf(long long from, long long to, keyboard_t keys,
                             keyboard_t key)
{
    for (long long t = from; t <= to; t += 10) {
        kbd_msg_t msg;
        if (scan(t, keys, &msg) && input_isLongPressOf(msg, key))
            return t;
    }

    return -1;
}

TEST_CASE("Long press of a key held alone", "[input][longpress]")
{
    kbd_msg_t msg;

    scan(0, 0, &msg);
    REQUIRE(scan(1000, KEY_5, &msg));
    REQUIRE(msg.long_press == 0);
    REQUIRE(firstLongOf(1010, 3000, KEY_5, KEY_5)
            == 1000 + input_longPressTimeout);
    scan(3010, 0, &msg);
}

TEST_CASE("Short click: no long press", "[input][longpress]")
{
    kbd_msg_t msg;

    scan(10000, 0, &msg);
    scan(10010, KEY_5, &msg);
    REQUIRE(firstLongOf(10020, 10150, KEY_5, KEY_5) == -1);
    REQUIRE(scan(10160, 0, &msg));
    REQUIRE(msg.long_press == 0);
    for (long long t = 10170; t < 12000; t += 10)
        REQUIRE(!scan(t, 0, &msg));
}

TEST_CASE("Bounce restarts the long-press timer", "[input][longpress]")
{
    kbd_msg_t msg;

    scan(20000, 0, &msg);
    scan(20000, KEY_5, &msg);
    scan(20005, 0, &msg);
    scan(20010, KEY_5, &msg);
    REQUIRE(firstLongOf(20020, 22000, KEY_5, KEY_5)
            == 20010 + input_longPressTimeout);
    scan(22010, 0, &msg);
}

TEST_CASE("MONI held first: its long press is not the one of 5",
          "[input][longpress]")
{
    kbd_msg_t msg;
    const keyboard_t both = KEY_MONI | KEY_5;

    scan(30000, 0, &msg);
    scan(30000, KEY_MONI, &msg);
    /* 5 clicked 300 ms later, while MONI is still held */
    REQUIRE(scan(30300, both, &msg));
    REQUIRE(msg.long_press == 0);

    /* MONI's timer ends with 5 held: the event carries both keys */
    bool sawMoni = false;
    long long t;
    for (t = 30310; t < 30300 + input_longPressTimeout; t += 10) {
        if (scan(t, both, &msg)) {
            REQUIRE(msg.long_press == 1);
            REQUIRE((msg.keys & KEY_5) != 0);
            REQUIRE(input_isLongPressOf(msg, KEY_MONI));
            REQUIRE(!input_isLongPressOf(msg, KEY_5));
            sawMoni = true;
        }
    }
    REQUIRE(sawMoni);

    /* The long press of 5 only once 5 itself has been held long enough */
    REQUIRE(firstLongOf(t, 32000, both, KEY_5)
            == 30300 + input_longPressTimeout);
    scan(32010, 0, &msg);
}

TEST_CASE("PC link long press of a key alone", "[input][longpress]")
{
    kbd_msg_t msg = {};

    msg.keys = KEY_5;
    msg.long_press = 1;
    REQUIRE(input_isLongPressOf(msg, KEY_5));
    msg.long_press = 0;
    REQUIRE(!input_isLongPressOf(msg, KEY_5));
}
