/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_NUMEDIT_H
#define UI_NUMEDIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * A numeric field being edited (an ID, talkgroup, colour code, DG-ID,
 * RAN, NAC): the same rules everywhere. Up/Down step the value as the
 * field does; a digit typed replaces the value, the next ones are
 * appended; a value past the maximum is refused and the value kept;
 * Enter takes the value unless it is under the minimum; Esc puts back
 * the value the edit started with.
 */
typedef struct
{
    uint32_t orig;  /**< The value when the edit started */
    uint8_t  typed; /**< Digits typed since the start or the last step */
} numEdit_t;

/** Results of numEdit_digit() and numEdit_enter() */
enum numEditResult
{
    NUM_EDIT_OK = 0,   /**< Taken */
    NUM_EDIT_OVER_MAX, /**< Refused: past the maximum, value kept */
    NUM_EDIT_UNDER_MIN /**< Refused: under the minimum, still editing */
};

/**
 * \brief Start editing a value.
 *
 * @param e: the edit.
 * @param v: the value now.
 */
void numEdit_begin(numEdit_t *e, uint32_t v);

/**
 * \brief A digit typed.
 *
 * @param e: the edit.
 * @param v: the value, replaced (first digit) or extended.
 * @param digit: 0 to 9.
 * @param max: the largest value of the field.
 * @param base: 10, or 16 (a NAC: A to F come from Up/Down).
 * @return NUM_EDIT_OK, or NUM_EDIT_OVER_MAX with *v unchanged.
 */
int numEdit_digit(numEdit_t *e, uint32_t *v, uint8_t digit, uint32_t max,
                  uint8_t base);

/**
 * \brief Up or Down stepped the value: the next digit starts a number.
 *
 * @param e: the edit.
 */
void numEdit_stepped(numEdit_t *e);

/**
 * \brief Enter pressed.
 *
 * @param v: the value.
 * @param min: the smallest value of the field.
 * @return NUM_EDIT_OK, or NUM_EDIT_UNDER_MIN.
 */
int numEdit_enter(uint32_t v, uint32_t min);

/**
 * \brief Esc pressed.
 *
 * @param e: the edit.
 * @return the value the edit started with.
 */
uint32_t numEdit_cancel(const numEdit_t *e);

#ifdef __cplusplus
}
#endif

#endif /* UI_NUMEDIT_H */
