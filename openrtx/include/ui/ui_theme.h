/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_THEME_H
#define UI_THEME_H

#include <stdbool.h>
#include <stdint.h>
#include "core/graphics.h"

/*
 * Colours of the default UI, one table per style (Settings > Display >
 * Style). Change a colour here, nowhere else.
 */

/** Mode colours, index of ui_theme_t.mode. */
enum uiModeColour
{
    UI_MC_ANALOG = 0,   /* FM, AM, USB, LSB */
    UI_MC_DMR,
    UI_MC_NXDN,
    UI_MC_YSF,
    UI_MC_DSTAR,
    UI_MC_M17,
    UI_MC_DPMR,
    UI_MC_TETRA,
    UI_MC_COUNT
};

typedef struct
{
    color_t text;           /**< Main text                              */
    color_t text_soft;      /**< Second line of a list, names           */
    color_t text_dim;       /**< Hints, values taken from elsewhere     */
    color_t fill_dim;       /**< Idle chip or segment                   */
    color_t divider;        /**< Lines under bars                       */
    color_t dw_divider;     /**< Between the two dual-watch panels      */
    color_t focus;          /**< PTT side, focus, selection stripe      */
    color_t tx;             /**< Transmitting                           */
    color_t rx;             /**< Receiving                              */
    color_t meter_hot;      /**< S-meter above S9                       */
    color_t chip;           /**< Neutral chip (lists, cards)            */
    color_t mark_vfo;       /**< "VFO" chip                             */
    color_t mark_mem;       /**< Channel number chip                    */
    color_t badge;          /**< Mode chip when mode_badges is false    */
    color_t badge_text;     /**< Text on a mode-coloured chip           */
    color_t sel_bg;         /**< Selected menu row                      */
    color_t sel_text;       /**< Text of the selected row               */
    color_t star;           /**< Default identity                       */
    color_t mode[UI_MC_COUNT];
    bool    mode_badges;    /**< Mode chips in the mode colour          */
    bool    sel_stripe;     /**< Selected row: stripe, not inverted     */
    bool    slim_titles;    /**< Menu titles in an 11 px bar            */
}
ui_theme_t;

/** Colours of the style in use. */
const ui_theme_t *ui_theme(void);

/** True with the Modern style. */
bool ui_styleModern(void);

/**
 * Compact header on the main screens: the Header setting once chosen,
 * otherwise what the style prefers.
 */
bool ui_headerCompactWanted(void);

/** Colour of an operating mode (OPMODE_*). */
color_t ui_modeColour(uint8_t opmode);

/**
 * Background of a selected list row: inverted (Classic) or a tinted row
 * with a 3 px stripe (Modern), hollow while editing.
 *
 * @return colour of the text on that row.
 */
color_t ui_drawSelection(int16_t y, uint16_t h, bool editing);

#endif /* UI_THEME_H */
