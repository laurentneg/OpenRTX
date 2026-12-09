/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifdef CONFIG_IDENTITIES

#include <stdio.h>
#include <string.h>
#include "interfaces/delays.h"
#include "ui/ui_default.h"
#include "ui/ui_identities.h"

/*
 * Menu > Identities: the list (a star marks the default) and the card of
 * one identity, one field per line. ui.c handles the keys.
 */

uiIdentities_t ui_ids;

#define LIST_ROW_H 13
#define EDIT_ROW_H 13
#define NOTICE_MS 2500

static const color_t grey = { 175, 175, 180, 255 };
static const color_t star_col = { 250, 200, 40, 255 };

uint8_t ui_identitySlotAt(const identityTable_t *t, uint8_t n)
{
    for (uint8_t i = 0; i < IDENTITY_MAX; i++) {
        if (!t->ids[i].used)
            continue;
        if (n == 0)
            return i;
        n--;
    }
    return IDENTITY_MAX;
}

uint8_t ui_identityRowOf(const identityTable_t *t, uint8_t slot)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < slot && i < IDENTITY_MAX; i++)
        if (t->ids[i].used)
            n++;
    return n;
}

void ui_identitiesNotice(const char *text)
{
    ui_ids.notice = text;
    ui_ids.notice_end = getTick() + NOTICE_MS;
}

static void textAt(uint16_t x, uint16_t base, fontSize_t fs, color_t col,
                   const char *s)
{
    gfx_print((point_t){ (int16_t)x, (int16_t)base }, fs, TEXT_ALIGN_LEFT,
              col, "%s", s);
}

static void fitText(char *dst, size_t len, fontSize_t fs, const char *src,
                    uint16_t w)
{
    size_t n = strlen(src);

    if (n >= len)
        n = len - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
    while (n > 0 && gfx_getTextWidth(fs, dst) > w)
        dst[--n] = '\0';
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
    gfx_drawHLine(layout.top_h, layout.hline_h, color_grey);
}

static void notice(void)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    uint16_t h = (uint16_t)(gfx_getFontHeight(fs) + 4);
    uint16_t y = (uint16_t)(CONFIG_SCREEN_HEIGHT - h);

    if (ui_ids.notice == NULL || getTick() > ui_ids.notice_end)
        return;
    gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH, h,
                 color_orange, true);
    gfx_print((point_t){ 0, (int16_t)(y + 2 + gfx_getFontAscent(fs)) }, fs,
              TEXT_ALIGN_CENTER, color_black, "%s", ui_ids.notice);
}

static void hint(const char *text)
{
    gfx_print((point_t){ 0, (int16_t)(CONFIG_SCREEN_HEIGHT - 3) },
              FONT_SIZE_6PT, TEXT_ALIGN_CENTER, color_dim, "%s", text);
}

/* Five-pointed star centred on (cx, cy): the default identity. */
static void star(int16_t cx, int16_t cy, color_t col)
{
    /* Outer points, radius 4, from the top clockwise. */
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

static void callOf(const identity_t *id, char *buf, size_t len)
{
    size_t n = 0;

    while (n < IDENTITY_CALL_LEN && n + 1 < len && id->callsign[n] != '\0' &&
           id->callsign[n] != ' ') {
        buf[n] = id->callsign[n];
        n++;
    }
    buf[n] = '\0';
}

void ui_drawIdentitiesList(void)
{
    const identityTable_t *t = &last_state.identities;
    uint8_t count = identity_count(t);
    uint16_t top = (uint16_t)(layout.top_h + 3);
    uint16_t asc8 = gfx_getFontAscent(FONT_SIZE_8PT);
    uint16_t asc6 = gfx_getFontAscent(FONT_SIZE_6PT);
    char right[8];
    char buf[24], fit[24];

    snprintf(right, sizeof(right), "%u/%u", count, IDENTITY_MAX);
    title("Identities", right);

    for (uint8_t r = 0; r < count; r++) {
        uint8_t slot = ui_identitySlotAt(t, r);
        const identity_t *id = &t->ids[slot];
        uint16_t y = (uint16_t)(top + r * LIST_ROW_H);
        bool sel = (r == ui_ids.pos);
        color_t fg = sel ? color_black : color_white;
        uint16_t cw;

        if (slot >= IDENTITY_MAX)
            break;
        if (sel)
            gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH,
                         LIST_ROW_H, color_white, true);
        if (slot == t->def)
            star(7, (int16_t)(y + LIST_ROW_H / 2), sel ? color_black
                                                       : star_col);

        /* Callsign on the right, label in what is left. */
        callOf(id, buf, sizeof(buf));
        if (buf[0] == '\0')
            snprintf(buf, sizeof(buf), "=");
        cw = gfx_getTextWidth(FONT_SIZE_6PT, buf);
        textAt((uint16_t)(CONFIG_SCREEN_WIDTH - 4 - cw),
               (uint16_t)(y + 3 + asc6), FONT_SIZE_6PT,
               sel ? color_black : grey, buf);

        identity_label(id, buf, sizeof(buf));
        if (buf[0] == '\0')
            snprintf(buf, sizeof(buf), "Identity %u", slot + 1);
        fitText(fit, sizeof(fit), FONT_SIZE_8PT, buf,
                (uint16_t)(CONFIG_SCREEN_WIDTH - 4 - cw - 6 - 15));
        textAt(15, (uint16_t)(y + 1 + asc8), FONT_SIZE_8PT, fg, fit);
    }

    if (ui_ids.confirm_delete) {
        uint8_t slot = ui_identitySlotAt(t, ui_ids.pos);
        uint16_t by = 44, bh = 44;

        identity_label(&t->ids[slot < IDENTITY_MAX ? slot : 0], buf, 13);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_black, true);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_red, false);
        gfx_print((point_t){ 0, (int16_t)(by + 18) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, color_white, "Delete %s?", buf);
        gfx_print((point_t){ 0, (int16_t)(by + 34) }, FONT_SIZE_6PT,
                  TEXT_ALIGN_CENTER, grey, "OK: delete   Esc: keep");
    } else if (top + count * LIST_ROW_H + 10 < CONFIG_SCREEN_HEIGHT) {
        hint("#=default  P1=new  P2=del");
    }

    notice();
}

/* Value of a row; *own is false when it comes from the default. */
static void editValue(uint8_t row, char *buf, size_t len, bool *own)
{
    const identityTable_t *t = &last_state.identities;
    const identity_t *c = &ui_ids.cur;
    identity_t eff;
    identityTable_t tmp;

    /* What the radio sends: this identity, gaps from the default. */
    tmp = *t;
    tmp.ids[ui_ids.slot] = *c;
    tmp.ids[ui_ids.slot].used = 1;
    identity_resolve(&tmp, (uint8_t)(ui_ids.slot + 1), &eff);
    *own = true;

    switch (row) {
        case IDE_LABEL:
            identity_label(c, buf, len);
            if (buf[0] == '\0')
                snprintf(buf, len, "-");
            break;
        case IDE_CALL:
            *own = c->callsign[0] != '\0' && c->callsign[0] != ' ';
            callOf(&eff, buf, len);
            if (buf[0] == '\0')
                snprintf(buf, len, "-");
            break;
        case IDE_SFX:
            *own = c->dstar_sfx[0] != '\0' && memcmp(c->dstar_sfx, "    ",
                                                     IDENTITY_SFX_LEN) != 0;
            snprintf(buf, len, "%.4s", eff.dstar_sfx);
            if (memcmp(buf, "    ", 4) == 0 || buf[0] == '\0')
                snprintf(buf, len, "-");
            break;
        case IDE_DMR:
            *own = c->dmr_id != 0;
            snprintf(buf, len, "%lu", (unsigned long)eff.dmr_id);
            break;
        case IDE_NXDN:
            *own = c->nxdn_src != 0;
            snprintf(buf, len, "%u", eff.nxdn_src);
            break;
        case IDE_DPMR:
            *own = c->dpmr_own != 0;
            snprintf(buf, len, "%lu", (unsigned long)eff.dpmr_own);
            break;
        case IDE_ISSI:
            *own = c->tetra_issi != 0;
            if (eff.tetra_issi != 0)
                snprintf(buf, len, "%lu", (unsigned long)eff.tetra_issi);
            else
                snprintf(buf, len, "-");
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

void ui_drawIdentityEdit(const char *typing)
{
    static const char *const labels[IDE_ROWS] = {
        "Label", "Callsign", "D-STAR sfx", "DMR ID", "NXDN src",
        "dPMR ID", "TETRA ISSI", "Save",
    };
    const identityTable_t *t = &last_state.identities;
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    char buf[24], fit[24];
    bool is_def = (ui_ids.slot == t->def);

    title(ui_ids.is_new ? "New identity" : "Identity",
          is_def ? "default" : NULL);

    for (uint8_t r = 0; r < IDE_ROWS; r++) {
        uint16_t y = (uint16_t)(layout.top_h + 2 + r * EDIT_ROW_H);
        bool sel = (r == ui_ids.row);
        bool typing_here = sel && ui_ids.typing && typing != NULL;
        color_t fg = (sel && !typing_here) ? color_black : color_white;
        bool own = true;
        uint16_t lw;

        if (sel)
            gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH,
                         EDIT_ROW_H, color_white, !typing_here);

        if (r == IDE_SAVE) {
            gfx_print((point_t){ 0, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                      TEXT_ALIGN_CENTER, sel ? color_black : color_green,
                      "%s", labels[r]);
            continue;
        }

        textAt(4, (uint16_t)(y + 2 + asc), FONT_SIZE_8PT, fg, labels[r]);
        lw = (uint16_t)(gfx_getTextWidth(FONT_SIZE_8PT, labels[r]) + 10);

        if (typing_here)
            snprintf(buf, sizeof(buf), "%s", typing);
        else
            editValue(r, buf, sizeof(buf), &own);
        fitText(fit, sizeof(fit), FONT_SIZE_8PT, buf,
                (uint16_t)(CONFIG_SCREEN_WIDTH - 8 - lw));

        /* Dim: taken from the default identity, or empty. */
        if (!sel && (!own || strcmp(fit, "-") == 0))
            fg = color_dim;
        gfx_print((point_t){ 4, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_RIGHT, fg, "%s", fit);
    }

    notice();
}

#endif /* CONFIG_IDENTITIES */
