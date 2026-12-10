/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_RANGES_H
#define UI_RANGES_H

#include <stdbool.h>
#include <stdint.h>
#include "core/scan_ranges.h"

/** Rows of the range card. */
enum rangeEditRow
{
    RGE_LABEL = 0,
    RGE_LO,
    RGE_HI,
    RGE_STEP,
    RGE_SAVE,
    RGE_ROWS
};

typedef struct
{
    uint8_t pos;            /**< Selected row of the list           */
    uint8_t slot;           /**< Slot being edited                  */
    scanRange_t cur;        /**< Range being edited                 */
    bool is_new;            /**< Editing a new range                */
    bool confirm_delete;    /**< List asks to confirm the delete    */
    uint8_t row;            /**< Card row                           */
    bool typing;            /**< Card row being typed               */
    const char *notice;     /**< One-line message, or NULL          */
    long long notice_end;   /**< Tick the message goes away         */
} uiRanges_t;

extern uiRanges_t ui_rng;

void ui_rangesNotice(const char *text);

/**
 * Frequency as "118.0000" (MHz, four decimals, trailing zeros of the
 * last two dropped).
 */
void ui_rangeFreq(uint32_t hz, char *buf, uint8_t len);

void ui_drawRangesList(void);

/**
 * @param typing: text being typed on the selected row, or NULL.
 */
void ui_drawRangeEdit(const char *typing);

#endif /* UI_RANGES_H */
