/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>
#include "interfaces/delays.h"
#include "ui/ui_default.h"
#include "ui/ui_ranges.h"
#include "ui/ui_theme.h"

/*
 * Menu > Scan > Ranges: the list of the named VFO scan ranges (a star
 * marks the default) and the card of one range. ui.c handles the keys.
 */

uiRanges_t ui_rng;

#define ROW_H     13
#define NOTICE_MS 2500

#define grey      (ui_theme()->text_soft)
#define star_col  (ui_theme()->star)
#define color_dim (ui_theme()->text_dim)

void ui_rangesNotice(const char *text)
{
    ui_rng.notice = text;
    ui_rng.notice_end = getTick() + NOTICE_MS;
}

void ui_rangeFreq(uint32_t hz, char *buf, uint8_t len)
{
    unsigned long mhz = hz / 1000000u;
    unsigned long frac = (hz % 1000000u) / 100u;   /* 4 decimals */

    if (frac % 100u == 0)
        snprintf(buf, len, "%lu.%02lu", mhz, frac / 100u);
    else
        snprintf(buf, len, "%lu.%04lu", mhz, frac);
}

static void textAt(uint16_t x, uint16_t base, fontSize_t fs, color_t col,
                   const char *s)
{
    gfx_print((point_t){ (int16_t)x, (int16_t)base }, fs, TEXT_ALIGN_LEFT,
              col, "%s", s);
}

static void title(const char *text, const char *right)
{
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "%s", text);
    if (right != NULL) {
        uint16_t w = gfx_getTextWidth(FONT_SIZE_6PT, right);
        textAt((uint16_t)(CONFIG_SCREEN_WIDTH - 3 - w),
               (uint16_t)(layout.top_h - 4), FONT_SIZE_6PT, color_dim, right);
    }
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);
}

static void notice(void)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    uint16_t h = (uint16_t)(gfx_getFontHeight(fs) + 4);
    uint16_t y = (uint16_t)(CONFIG_SCREEN_HEIGHT - h);

    if (ui_rng.notice == NULL || getTick() > ui_rng.notice_end)
        return;
    gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH, h,
                 color_orange, true);
    gfx_print((point_t){ 0, (int16_t)(y + 2 + gfx_getFontAscent(fs)) }, fs,
              TEXT_ALIGN_CENTER, color_black, "%s", ui_rng.notice);
}

/* Five-pointed star centred on (cx, cy): the default range. */
static void star(int16_t cx, int16_t cy, color_t col)
{
    static const int8_t px[5] = { 0, 4, 2, -2, -4 };
    static const int8_t py[5] = { -4, -1, 4, 4, -1 };

    for (uint8_t i = 0; i < 5; i++) {
        uint8_t j = (uint8_t)((i + 2) % 5);
        gfx_drawLine((point_t){ (int16_t)(cx + px[i]), (int16_t)(cy + py[i]) },
                     (point_t){ (int16_t)(cx + px[j]), (int16_t)(cy + py[j]) },
                     col);
    }
    gfx_drawRect((point_t){ (int16_t)(cx - 1), (int16_t)(cy - 1) }, 3, 3, col,
                 true);
}

/* One bound in MHz, with dec decimals at most, trailing zeros dropped. */
static void mhzText(uint32_t hz, uint8_t dec, char *buf, uint8_t len)
{
    unsigned long mhz = hz / 1000000u;
    unsigned long frac = hz % 1000000u;
    uint8_t n;

    for (n = 6; n > dec; n--)
        frac = (frac + 5u) / 10u;
    if (n == 0 || frac == 0) {
        snprintf(buf, len, "%lu", mhz + (n == 0 ? frac : 0));
        return;
    }
    while (n > 0 && frac % 10u == 0) {
        frac /= 10u;
        n--;
    }
    snprintf(buf, len, "%lu.%0*lu", mhz % 100000u, (int)(n & 7u),
             frac % 1000000u);
}

/* "118-137": as many decimals as fit in w. */
static void bounds(const scanRange_t *r, char *buf, uint8_t len, uint16_t w)
{
    char a[14], b[14];

    for (int8_t dec = 4; dec >= 0; dec--) {
        mhzText(r->lo, (uint8_t)dec, a, sizeof(a));
        mhzText(r->hi, (uint8_t)dec, b, sizeof(b));
        snprintf(buf, len, "%s-%s", a, b);
        if (gfx_getTextWidth(FONT_SIZE_6PT, buf) <= w)
            return;
    }
}

void ui_drawRangesList(void)
{
    const scanRangeTable_t *t = &last_state.scan_ranges;
    uint8_t count = scan_ranges_count(t);
    uint16_t top = (uint16_t)(layout.top_h + 3);
    uint16_t asc8 = gfx_getFontAscent(FONT_SIZE_8PT);
    uint16_t asc6 = gfx_getFontAscent(FONT_SIZE_6PT);
    uint8_t rows = (uint8_t)((CONFIG_SCREEN_HEIGHT - top - 10) / ROW_H);
    uint8_t first = 0;
    char right[8];
    char buf[28];

    snprintf(right, sizeof(right), "%u/%u", count, SCAN_RANGE_MAX);
    title("Ranges", right);

    if (rows == 0)
        rows = 1;
    if (ui_rng.pos >= rows)
        first = (uint8_t)(ui_rng.pos - rows + 1);

    for (uint8_t r = first; r < count && r < first + rows; r++) {
        uint8_t slot = scan_ranges_slot_at(t, r);
        const scanRange_t *rg = &t->r[slot];
        uint16_t y = (uint16_t)(top + (r - first) * ROW_H);
        bool sel = (r == ui_rng.pos);
        color_t fg = sel ? color_black : color_white;
        uint16_t bw, lw;

        if (slot >= SCAN_RANGE_MAX)
            break;
        if (sel)
            fg = ui_drawSelection((int16_t)y, ROW_H, false);
        if (slot + 1 == t->def)
            star(7, (int16_t)(y + ROW_H / 2),
                 (sel && !ui_theme()->sel_stripe) ? fg : star_col);

        /* Label first, the bounds in what is left. */
        scan_range_label(rg, buf, sizeof(buf));
        lw = gfx_getTextWidth(FONT_SIZE_8PT, buf);
        textAt(15, (uint16_t)(y + 1 + asc8), FONT_SIZE_8PT, fg, buf);

        bounds(rg, buf, sizeof(buf),
               (uint16_t)(CONFIG_SCREEN_WIDTH - 4 - 15 - lw - 5));
        bw = gfx_getTextWidth(FONT_SIZE_6PT, buf);
        textAt((uint16_t)(CONFIG_SCREEN_WIDTH - 4 - bw),
               (uint16_t)(y + 3 + asc6), FONT_SIZE_6PT, sel ? fg : grey, buf);
    }

    if (count == 0)
        gfx_print((point_t){ 0, (int16_t)(top + 20) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, grey, "No range");

    if (ui_rng.confirm_delete) {
        uint8_t slot = scan_ranges_slot_at(t, ui_rng.pos);
        uint16_t by = 44, bh = 44;

        scan_range_label(&t->r[slot < SCAN_RANGE_MAX ? slot : 0], buf, 12);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_black, true);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_red, false);
        gfx_print((point_t){ 0, (int16_t)(by + 18) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, color_white, "Delete %s?", buf);
        gfx_print((point_t){ 0, (int16_t)(by + 34) }, FONT_SIZE_6PT,
                  TEXT_ALIGN_CENTER, grey, "OK: delete   Esc: keep");
    } else if (top + count * ROW_H + 10 < CONFIG_SCREEN_HEIGHT) {
        gfx_print((point_t){ 0, (int16_t)(CONFIG_SCREEN_HEIGHT - 3) },
                  FONT_SIZE_6PT, TEXT_ALIGN_CENTER, color_dim, "%s",
                  "#=default  P1=new  P2=del");
    }

    notice();
}

static void editValue(uint8_t row, char *buf, uint8_t len)
{
    const scanRange_t *c = &ui_rng.cur;

    switch (row) {
        case RGE_LABEL:
            scan_range_label(c, buf, len);
            if (buf[0] == '\0')
                snprintf(buf, len, "-");
            break;
        case RGE_LO:
        case RGE_HI: {
            uint32_t f = (row == RGE_LO) ? c->lo : c->hi;

            if (f == 0) {
                snprintf(buf, len, "-");
                break;
            }
            ui_rangeFreq(f, buf, len);
            strncat(buf, " MHz", len - strlen(buf) - 1);
            break;
        }
        case RGE_STEP:
            if (c->step == 0)
                snprintf(buf, len, "VFO step");
            else if (c->step % 1000u == 0)
                snprintf(buf, len, "%lu kHz", (unsigned long)(c->step / 1000u));
            else
                snprintf(buf, len, "%lu.%02lu kHz",
                         (unsigned long)(c->step / 1000u),
                         (unsigned long)((c->step % 1000u) / 10u));
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

void ui_drawRangeEdit(const char *typing)
{
    static const char *const labels[RGE_ROWS] = {
        "Label", "Low", "High", "Step", "Save",
    };
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    char buf[24];
    bool is_def = (ui_rng.slot + 1 == last_state.scan_ranges.def);

    title(ui_rng.is_new ? "New range" : "Range", is_def ? "default" : NULL);

    for (uint8_t r = 0; r < RGE_ROWS; r++) {
        uint16_t y = (uint16_t)(layout.top_h + 2 + r * ROW_H);
        bool sel = (r == ui_rng.row);
        bool typing_here = sel && ui_rng.typing && typing != NULL;
        color_t fg = (sel && !typing_here) ? color_black : color_white;

        if (sel)
            fg = ui_drawSelection((int16_t)y, ROW_H, typing_here);

        if (r == RGE_SAVE) {
            gfx_print((point_t){ 0, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                      TEXT_ALIGN_CENTER, sel ? fg : color_green,
                      "%s", labels[r]);
            continue;
        }

        textAt(4, (uint16_t)(y + 2 + asc), FONT_SIZE_8PT, fg, labels[r]);
        if (typing_here)
            snprintf(buf, sizeof(buf), "%s", typing);
        else
            editValue(r, buf, sizeof(buf));
        if (!sel && strcmp(buf, "-") == 0)
            fg = color_dim;
        gfx_print((point_t){ 4, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_RIGHT, fg, "%s", buf);
    }

    /* Size of the list, for a step finer than the range calls for. */
    {
        uint32_t step = ui_rng.cur.step ? ui_rng.cur.step
                                        : freq_steps[last_state.step_index];
        uint16_t n = scan_range_entries(ui_rng.cur.lo, ui_rng.cur.hi,
                                        step ? step : 12500u);
        uint16_t y = (uint16_t)(layout.top_h + 2 + RGE_ROWS * ROW_H + 12);

        if (n > 0 && y < CONFIG_SCREEN_HEIGHT)
            gfx_print((point_t){ 0, (int16_t)y }, FONT_SIZE_6PT,
                      TEXT_ALIGN_CENTER, color_dim, "%u%s channels", n,
                      n == 65535 ? "+" : "");
    }

    notice();
}
