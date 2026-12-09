/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/state.h"
#include "rtx/rtx.h"
#include "ui/ui_default.h"
#include "ui/ui_theme.h"

#define C(r, g, b) { r, g, b, 255 }

/* Mode colours shared by both styles (caller card, last heard). */
#define MODE_COLOURS(analog)                                              \
    {                                                                     \
        [UI_MC_ANALOG] = analog,                                          \
        [UI_MC_DMR]    = C(170, 100, 255),   /* violet */                 \
        [UI_MC_NXDN]   = C(60, 205, 95),     /* green  */                 \
        [UI_MC_YSF]    = C(40, 205, 235),    /* cyan   */                 \
        [UI_MC_DSTAR]  = C(245, 205, 40),    /* yellow */                 \
        [UI_MC_M17]    = C(245, 110, 190),   /* pink   */                 \
        [UI_MC_DPMR]   = C(70, 140, 255),    /* blue   */                 \
        [UI_MC_TETRA]  = C(205, 90, 60),     /* brick  */                 \
    }

/* The look the radio had so far. */
static const ui_theme_t classic =
{
    .text        = C(255, 255, 255),
    .text_soft   = C(175, 175, 180),
    .text_dim    = C(85, 85, 90),
    .fill_dim    = C(85, 85, 90),
    .divider     = C(60, 60, 60),
    .dw_divider  = C(20, 110, 220),
    .focus       = C(235, 140, 30),
    .tx          = C(220, 40, 45),
    .rx          = C(30, 175, 75),
    .meter_hot   = C(220, 40, 45),
    .chip        = C(38, 38, 48),
    .mark_vfo    = C(20, 110, 220),
    .mark_mem    = C(235, 140, 30),
    .badge       = C(20, 110, 220),
    .badge_text  = C(255, 255, 255),
    .sel_bg      = C(255, 255, 255),
    .sel_text    = C(0, 0, 0),
    .star        = C(250, 200, 40),
    .mode        = MODE_COLOURS(C(255, 255, 255)),
    .mode_badges = false,
    .sel_stripe  = false,
    .slim_titles = false,
};

/*
 * Modern: one colour per mode on badges and edges, orange only for the
 * PTT side and the focus, red only for TX. No text grey darker than
 * #9A9A9A.
 */
static const ui_theme_t modern =
{
    .text        = C(255, 255, 255),
    .text_soft   = C(185, 185, 190),
    .text_dim    = C(154, 154, 154),
    .fill_dim    = C(70, 70, 76),
    .divider     = C(64, 64, 70),
    .dw_divider  = C(64, 64, 70),
    .focus       = C(235, 140, 30),
    .tx          = C(220, 40, 45),
    .rx          = C(30, 175, 75),
    .meter_hot   = C(250, 180, 19),
    .chip        = C(40, 40, 50),
    .mark_vfo    = C(52, 52, 62),
    .mark_mem    = C(52, 52, 62),
    .badge       = C(154, 154, 154),
    .badge_text  = C(0, 0, 0),
    .sel_bg      = C(58, 40, 18),
    .sel_text    = C(255, 255, 255),
    .star        = C(250, 200, 40),
    .mode        = MODE_COLOURS(C(154, 154, 154)),
    .mode_badges = true,
    .sel_stripe  = true,
    .slim_titles = true,
};

bool ui_styleModern(void)
{
    return last_state.settings.ui_style == UI_STYLE_MODERN;
}

const ui_theme_t *ui_theme(void)
{
    return ui_styleModern() ? &modern : &classic;
}

bool ui_headerCompactWanted(void)
{
    if (last_state.settings.header_set)
        return last_state.settings.header_style == HEADER_COMPACT;
    return ui_styleModern() ||
           last_state.settings.header_style == HEADER_COMPACT;
}

color_t ui_modeColour(uint8_t opmode)
{
    const ui_theme_t *t = ui_theme();

    switch (opmode)
    {
        case OPMODE_DMR:
            return t->mode[UI_MC_DMR];
        case OPMODE_NXDN:
            return t->mode[UI_MC_NXDN];
        case OPMODE_YSF:
            return t->mode[UI_MC_YSF];
        case OPMODE_DSTAR:
            return t->mode[UI_MC_DSTAR];
        case OPMODE_M17:
            return t->mode[UI_MC_M17];
        case OPMODE_DPMR:
            return t->mode[UI_MC_DPMR];
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            return t->mode[UI_MC_TETRA];
#endif
        default:
            return t->mode[UI_MC_ANALOG];
    }
}

color_t ui_drawSelection(int16_t y, uint16_t h, bool editing)
{
    const ui_theme_t *t = ui_theme();

    if (!t->sel_stripe)
    {
        gfx_drawRect((point_t){ 0, y }, CONFIG_SCREEN_WIDTH, h, t->sel_bg,
                     !editing);
        return editing ? t->text : t->sel_text;
    }

    gfx_drawRect((point_t){ 0, y }, CONFIG_SCREEN_WIDTH, h, t->sel_bg, true);
    gfx_drawRect((point_t){ 0, y }, 3, h, t->focus, true);
    if (editing)
        gfx_drawRect((point_t){ 3, y }, CONFIG_SCREEN_WIDTH - 3, h,
                     t->focus, false);
    return t->sel_text;
}
