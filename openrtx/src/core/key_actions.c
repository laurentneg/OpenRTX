/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/key_actions.h"

#define BITS 6u
#define MASK 0x3Fu

static const char *const names[] = {
    "None",      "Dual Watch",  "Reverse",    "Mono",
    "Squelch",   "Step",        "Power",      "Mode",
    "Bandwidth", "CTCSS/DCS",   "Tone Burst", "DW Hold",
    "Extended RX", "Ch Display", "Header",    "Brightness",
    "Flashlight", "Close Call",
};

#ifndef __cplusplus
_Static_assert(sizeof(names) / sizeof(names[0]) == KEY_ACT_COUNT,
               "a name for each action");
_Static_assert(KEY_ACT_COUNT <= MASK + 1u, "an action fits its bits");
_Static_assert(sizeof(((settings_t *)0)->key_actions) * 8u ==
                   KEY_ACT_KEYS * BITS,
               "every key has its bits");
#endif

uint8_t key_action_digit(uint8_t n)
{
    return (uint8_t)((n < 4) ? n + 1 : n + 2);
}

/* Position of a digit in the bits, -1 when it cannot be set. */
static int slot_of(uint8_t digit)
{
    if (digit < 1 || digit > 9 || digit == 5)
        return -1;
    return (digit < 5) ? digit - 1 : digit - 2;
}

keyAction_t key_action_get(const settings_t *s, uint8_t digit)
{
    int slot = slot_of(digit);
    uint8_t v = 0;

    if (slot < 0)
        return KEY_ACT_NONE;
    for (unsigned i = 0; i < BITS; i++)
    {
        unsigned b = (unsigned)slot * BITS + i;

        if (s->key_actions[b / 8] & (1u << (b % 8)))
            v |= (uint8_t)(1u << i);
    }
    return (v < KEY_ACT_COUNT) ? (keyAction_t)v : KEY_ACT_NONE;
}

void key_action_set(settings_t *s, uint8_t digit, keyAction_t act)
{
    int slot = slot_of(digit);

    if (slot < 0 || act >= KEY_ACT_COUNT)
        return;
    for (unsigned i = 0; i < BITS; i++)
    {
        unsigned b = (unsigned)slot * BITS + i;
        uint8_t m = (uint8_t)(1u << (b % 8));

        if ((unsigned)act & (1u << i))
            s->key_actions[b / 8] |= m;
        else
            s->key_actions[b / 8] &= (uint8_t)~m;
    }
}

const char *key_action_name(keyAction_t act)
{
    return (act < KEY_ACT_COUNT) ? names[act] : names[KEY_ACT_NONE];
}

keyAction_t key_action_step(keyAction_t act, int dir)
{
    int v = ((int)act + dir) % (int)KEY_ACT_COUNT;

    if (v < 0)
        v += KEY_ACT_COUNT;
    return (keyAction_t)v;
}
