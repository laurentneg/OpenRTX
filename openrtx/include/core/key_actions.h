/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KEY_ACTIONS_H
#define KEY_ACTIONS_H

#include <stdbool.h>
#include <stdint.h>
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * What a long press of a keypad digit changes on the main screens
 * (Settings > Key Shortcuts). Keys 1 to 9 but 5, whose long press opens
 * the spectrum. The numbers are saved in settings_t.key_actions, 6 bits
 * a key: never reorder, append before KEY_ACT_COUNT (63 at most).
 */
typedef enum
{
    KEY_ACT_NONE = 0,       /**< the digit acts at once, as before */
    KEY_ACT_DUAL_WATCH,
    KEY_ACT_REVERSE,
    KEY_ACT_MONO,
    KEY_ACT_SQUELCH,
    KEY_ACT_STEP,
    KEY_ACT_POWER,
    KEY_ACT_MODE,
    KEY_ACT_BANDWIDTH,
    KEY_ACT_CTCSS,
    KEY_ACT_TONE_BURST,
    KEY_ACT_DW_HOLD,
    KEY_ACT_EXTENDED_RX,
    KEY_ACT_CH_DISPLAY,
    KEY_ACT_HEADER,
    KEY_ACT_BRIGHTNESS,
    KEY_ACT_FLASHLIGHT,
    KEY_ACT_CLOSE_CALL,
    KEY_ACT_COUNT
}
keyAction_t;

/** Keys that can be set. */
#define KEY_ACT_KEYS 8

/** @return the digit of the n-th key that can be set (1-4, 6-9). */
uint8_t key_action_digit(uint8_t n);

/**
 * @param digit: keypad digit.
 * @return its action, KEY_ACT_NONE for a digit that cannot be set or an
 * action this firmware does not know.
 */
keyAction_t key_action_get(const settings_t *s, uint8_t digit);

/** Set the action of a digit; one that cannot be set is ignored. */
void key_action_set(settings_t *s, uint8_t digit, keyAction_t act);

/** @return the name shown for an action. */
const char *key_action_name(keyAction_t act);

/** @return the action dir places after act in the list, wrapping. */
keyAction_t key_action_step(keyAction_t act, int dir);

#ifdef __cplusplus
}
#endif

#endif /* KEY_ACTIONS_H */
