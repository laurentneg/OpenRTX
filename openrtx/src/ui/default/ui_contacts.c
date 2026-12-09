/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifdef CONFIG_CONTACTS_DB

#include <stdio.h>
#include <string.h>
#include "interfaces/delays.h"
#include "rtx/rtx.h"
#include "ui/ui_contacts.h"
#include "ui/ui_default.h"
#include "ui/ui_theme.h"

uiContacts_t ui_contacts;

#define LIST_ROW_H 13
#define EDIT_ROW_H 14
#define NOTICE_MS 2500

/* Colours of the style in use (ui_theme.c). */
#define grey     (ui_theme()->text_soft)
#define chip_bg  (ui_theme()->chip)
#define color_dim (ui_theme()->text_dim)

color_t ui_contactColour(uint8_t mode)
{
    const ui_theme_t *t = ui_theme();

    switch (mode) {
        case CONTACT_DMR:
            return t->mode[UI_MC_DMR];
        case CONTACT_NXDN:
            return t->mode[UI_MC_NXDN];
        case CONTACT_DPMR:
            return t->mode[UI_MC_DPMR];
        case CONTACT_YSF:
            return t->mode[UI_MC_YSF];
        case CONTACT_DSTAR:
            return t->mode[UI_MC_DSTAR];
        case CONTACT_M17:
            return t->mode[UI_MC_M17];
        case CONTACT_TETRA:
            return t->mode[UI_MC_TETRA];
        default:
            return color_white;
    }
}

uint8_t ui_contactModeOf(uint8_t opmode)
{
    switch (opmode) {
        case OPMODE_DMR:
            return CONTACT_DMR;
        case OPMODE_NXDN:
            return CONTACT_NXDN;
        case OPMODE_DPMR:
            return CONTACT_DPMR;
        case OPMODE_YSF:
            return CONTACT_YSF;
        case OPMODE_DSTAR:
            return CONTACT_DSTAR;
        case OPMODE_M17:
            return CONTACT_M17;
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            return CONTACT_TETRA;
#endif
        default:
            return CONTACT_ANY_MODE;
    }
}

static uint16_t listTop(void)
{
    return (uint16_t)(layout.top_h + 17);
}

static uint32_t listRows(void)
{
    return (uint32_t)((CONFIG_SCREEN_HEIGHT - listTop()) / LIST_ROW_H);
}

static const char *searchText(void)
{
    return (ui_contacts.search[0] == '_') ? "" : ui_contacts.search;
}

void ui_contactsRefresh(void)
{
    uint32_t rows = listRows();

    ui_contacts.count = contacts_select(searchText());
    if (ui_contacts.pos >= ui_contacts.count)
        ui_contacts.pos = ui_contacts.count ? ui_contacts.count - 1 : 0;
    if (ui_contacts.pos < ui_contacts.top)
        ui_contacts.top = ui_contacts.pos;
    if (ui_contacts.pos >= ui_contacts.top + rows)
        ui_contacts.top = ui_contacts.pos - rows + 1;
}

void ui_contactsNotice(const char *text)
{
    ui_contacts.notice = text;
    ui_contacts.notice_end = getTick() + NOTICE_MS;
}

/* Cut text to a pixel width. */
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

static uint16_t chip(uint16_t x, uint16_t y, color_t bg, color_t fg,
                     const char *s)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    uint16_t w = (uint16_t)(gfx_getTextWidth(fs, s) + 6);
    uint16_t h = (uint16_t)(gfx_getFontAscent(fs) +
                            gfx_getFontDescent(fs) + 3);

    if (x + w > CONFIG_SCREEN_WIDTH - 3)
        return 0;
    gfx_drawRect((point_t){ (int16_t)x, (int16_t)y }, w, h, bg, true);
    textAt((uint16_t)(x + 3), (uint16_t)(y + 1 + gfx_getFontAscent(fs)), fs,
           fg, s);
    return (uint16_t)(w + 3);
}

static void notice(void)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    uint16_t h = (uint16_t)(gfx_getFontHeight(fs) + 4);
    uint16_t y = (uint16_t)(CONFIG_SCREEN_HEIGHT - h);

    if (ui_contacts.notice == NULL || getTick() > ui_contacts.notice_end)
        return;
    gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH, h,
                 color_orange, true);
    gfx_print((point_t){ 0, (int16_t)(y + 2 + gfx_getFontAscent(fs)) }, fs,
              TEXT_ALIGN_CENTER, color_black, "%s", ui_contacts.notice);
}

static void hint(const char *text)
{
    const fontSize_t fs = FONT_SIZE_6PT;

    gfx_print((point_t){ 0, (int16_t)(CONFIG_SCREEN_HEIGHT - 3) }, fs,
              TEXT_ALIGN_CENTER, color_dim, "%s", text);
}

/*
 * The list: a search box, then one contact per row with its callsign,
 * name and mode. Contacts edited on the radio come first.
 */
void ui_drawContactsList(const char *typing)
{
    char count[12];
    char buf[24];
    uint16_t sy = (uint16_t)(layout.top_h + 2);
    uint16_t sh = 13;
    uint32_t rows = listRows();
    uint16_t asc8 = gfx_getFontAscent(FONT_SIZE_8PT);
    uint16_t asc6 = gfx_getFontAscent(FONT_SIZE_6PT);

    snprintf(count, sizeof(count), "%lu", (unsigned long)ui_contacts.count);
    title("Contacts", count);

    /* Search box */
    gfx_drawRect((point_t){ 2, (int16_t)sy }, CONFIG_SCREEN_WIDTH - 4, sh,
                 (typing != NULL) ? color_white : color_dim, false);
    if (typing != NULL)
        textAt(6, (uint16_t)(sy + 2 + asc8), FONT_SIZE_8PT, color_white,
               typing);
    else
        textAt(6, (uint16_t)(sy + 3 + asc6), FONT_SIZE_6PT, color_dim,
               "Type a callsign to search");

    if (ui_contacts.count == 0) {
        uint16_t y = (uint16_t)(listTop() + 24);
        gfx_print((point_t){ 0, (int16_t)y }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, color_white, "%s",
                  (typing != NULL) ? "No match" : "No contacts");
        gfx_print((point_t){ 0, (int16_t)(y + 16) }, FONT_SIZE_6PT,
                  TEXT_ALIGN_CENTER, grey, "P1: new contact");
        if (typing == NULL)
            gfx_print((point_t){ 0, (int16_t)(y + 28) }, FONT_SIZE_6PT,
                      TEXT_ALIGN_CENTER, grey, "Import: c62_contacts.py");
        notice();
        return;
    }

    for (uint32_t i = 0; i < rows; i++) {
        uint32_t pos = ui_contacts.top + i;
        uint16_t y = (uint16_t)(listTop() + i * LIST_ROW_H);
        bool sel = (pos == ui_contacts.pos);
        color_t fg = sel ? color_black : color_white;
        color_t col;
        dbContact_t c;
        const char *mode;
        uint16_t mw, x_tag, x_name;

        if (pos >= ui_contacts.count || !contacts_selected(pos, &c))
            break;

        col = ui_contactColour(c.mode);
        mode = contacts_modeName(c.mode);
        mw = gfx_getTextWidth(FONT_SIZE_6PT, mode);
        x_tag = (uint16_t)(CONFIG_SCREEN_WIDTH - 7 - mw);

        /* Classic leaves a gap for the scroll bar. */
        if (sel && !ui_theme()->sel_stripe)
            gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH - 4,
                         LIST_ROW_H, color_white, true);
        else if (sel)
            fg = ui_drawSelection((int16_t)y, LIST_ROW_H, false);
        gfx_drawRect((point_t){ 0, (int16_t)(y + 2) }, 2, LIST_ROW_H - 4, col,
                     true);

        if (c.call[0] != '\0')
            snprintf(buf, sizeof(buf), "%s", c.call);
        else
            snprintf(buf, sizeof(buf), "%lu", (unsigned long)c.id);
        textAt(5, (uint16_t)(y + 2 + asc8), FONT_SIZE_8PT, fg, buf);

        /* Names line up after the usual callsign width, or the callsign. */
        x_name = (uint16_t)(5 + gfx_getTextWidth(FONT_SIZE_8PT, buf) + 5);
        if (x_name < 52)
            x_name = 52;
        if (x_name + 8 < x_tag) {
            fitText(buf, sizeof(buf), FONT_SIZE_6PT, c.name,
                    (uint16_t)(x_tag - 4 - x_name));
            textAt(x_name, (uint16_t)(y + 3 + asc6), FONT_SIZE_6PT,
                   sel ? fg : grey, buf);
        }
        textAt(x_tag, (uint16_t)(y + 3 + asc6), FONT_SIZE_6PT,
               (sel && !ui_theme()->sel_stripe) ? fg : col, mode);
    }

    /* Scroll bar */
    if (ui_contacts.count > rows) {
        uint16_t area = (uint16_t)(rows * LIST_ROW_H);
        uint16_t h = (uint16_t)(area * rows / ui_contacts.count);
        uint16_t y;

        if (h < 4)
            h = 4;
        y = (uint16_t)(listTop() + (uint32_t)(area - h) * ui_contacts.top /
                                   (ui_contacts.count - rows));
        gfx_drawRect((point_t){ CONFIG_SCREEN_WIDTH - 2, (int16_t)listTop() },
                     2, area, chip_bg, true);
        gfx_drawRect((point_t){ CONFIG_SCREEN_WIDTH - 2, (int16_t)y }, 2, h,
                     grey, true);
    }

    notice();
}

/* Callsign large, name, city, then mode, ID and call type chips. */
void ui_drawContactCard(void)
{
    const dbContact_t *c = &ui_contacts.cur;
    color_t col = ui_contactColour(c->mode);
    uint16_t x0 = 9;
    uint16_t w = (uint16_t)(CONFIG_SCREEN_WIDTH - x0 - 6);
    uint16_t y = (uint16_t)(layout.top_h + 4);
    uint16_t h = (uint16_t)(CONFIG_SCREEN_HEIGHT - 16 - y);
    fontSize_t big = FONT_SIZE_16PT;
    char buf[24];
    uint16_t base, x;

    title("Contact", NULL);
    gfx_drawRect((point_t){ 2, (int16_t)y }, CONFIG_SCREEN_WIDTH - 4, h, col,
                 false);
    gfx_drawRect((point_t){ 2, (int16_t)y }, 3, h, col, true);

    if (c->call[0] != '\0')
        snprintf(buf, sizeof(buf), "%s", c->call);
    else
        snprintf(buf, sizeof(buf), "%lu", (unsigned long)c->id);
    if (gfx_getTextWidth(big, buf) > w)
        big = FONT_SIZE_12PT;
    base = (uint16_t)(y + 4 + gfx_getFontAscent(big));
    textAt(x0, base, big, color_white, buf);

    base = (uint16_t)(base + gfx_getFontDescent(big) + 4 +
                      gfx_getFontAscent(FONT_SIZE_8PT));
    fitText(buf, sizeof(buf), FONT_SIZE_8PT,
            c->name[0] ? c->name : "(no name)", w);
    textAt(x0, base, FONT_SIZE_8PT, c->name[0] ? color_white : color_dim,
           buf);

    base = (uint16_t)(base + gfx_getFontHeight(FONT_SIZE_8PT) + 3);
    if (c->city[0] != '\0') {
        fitText(buf, sizeof(buf), FONT_SIZE_8PT, c->city, w);
        textAt(x0, base, FONT_SIZE_8PT, grey, buf);
    }

    x = x0;
    y = (uint16_t)(y + h - 4 - gfx_getFontAscent(FONT_SIZE_6PT) -
                   gfx_getFontDescent(FONT_SIZE_6PT) - 3);
    x = (uint16_t)(x + chip(x, y, col, color_black,
                            contacts_modeName(c->mode)));
    if (c->id != 0) {
        snprintf(buf, sizeof(buf), "ID %lu", (unsigned long)c->id);
        x = (uint16_t)(x + chip(x, y, chip_bg, color_white, buf));
    }
    if (c->mode == CONTACT_DMR || c->mode == CONTACT_NXDN ||
        c->mode == CONTACT_DPMR || c->mode == CONTACT_TETRA)
        x = (uint16_t)(x + chip(x, y, chip_bg, color_white,
                                (c->flags & CONTACT_GROUP) ? "Group"
                                                           : "Private"));
    (void)x;

    if (ui_contacts.confirm_delete) {
        uint16_t by = 44, bh = 44;

        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_black, true);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_red, false);
        snprintf(buf, sizeof(buf), "Delete %s?",
                 c->call[0] ? c->call : "contact");
        gfx_print((point_t){ 0, (int16_t)(by + 18) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, color_white, "%s", buf);
        gfx_print((point_t){ 0, (int16_t)(by + 34) }, FONT_SIZE_6PT,
                  TEXT_ALIGN_CENTER, grey, "OK: delete   Esc: keep");
    } else {
        hint("OK edit  P2 delete  P1 new");
    }

    notice();
}

static void editValue(uint8_t row, char *buf, size_t len)
{
    const dbContact_t *c = &ui_contacts.cur;

    switch (row) {
        case CED_CALL:
            snprintf(buf, len, "%s", c->call[0] ? c->call : "-");
            break;
        case CED_NAME:
            snprintf(buf, len, "%s", c->name[0] ? c->name : "-");
            break;
        case CED_CITY:
            snprintf(buf, len, "%s", c->city[0] ? c->city : "-");
            break;
        case CED_MODE:
            snprintf(buf, len, "%s", contacts_modeName(c->mode));
            break;
        case CED_ID:
            if (c->id != 0)
                snprintf(buf, len, "%lu", (unsigned long)c->id);
            else
                snprintf(buf, len, "-");
            break;
        case CED_TYPE:
            snprintf(buf, len, "%s",
                     (c->flags & CONTACT_GROUP) ? "Group" : "Private");
            break;
        default:
            buf[0] = '\0';
            break;
    }
}

void ui_drawContactEdit(const char *typing)
{
    static const char *const labels[CED_ROWS] = {
        "Callsign", "Name", "City", "Mode", "ID", "Type", "Save",
    };
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    char buf[24], fit[24];

    title(ui_contacts.is_new ? "New contact" : "Edit contact", NULL);

    for (uint8_t r = 0; r < CED_ROWS; r++) {
        uint16_t y = (uint16_t)(layout.top_h + 2 + r * EDIT_ROW_H);
        bool sel = (r == ui_contacts.row);
        bool typing_here = sel && ui_contacts.typing && typing != NULL;
        color_t fg = (sel && !typing_here) ? color_black : color_white;
        uint16_t lw;

        if (sel)
            fg = ui_drawSelection((int16_t)y, EDIT_ROW_H, typing_here);

        if (r == CED_SAVE) {
            gfx_print((point_t){ 0, (int16_t)(y + 3 + asc) }, FONT_SIZE_8PT,
                      TEXT_ALIGN_CENTER, sel ? fg : color_green,
                      "%s", labels[r]);
            continue;
        }

        textAt(4, (uint16_t)(y + 3 + asc), FONT_SIZE_8PT, fg, labels[r]);
        lw = (uint16_t)(gfx_getTextWidth(FONT_SIZE_8PT, labels[r]) + 10);

        if (typing_here)
            snprintf(buf, sizeof(buf), "%s", typing);
        else
            editValue(r, buf, sizeof(buf));
        fitText(fit, sizeof(fit), FONT_SIZE_8PT, buf,
                (uint16_t)(CONFIG_SCREEN_WIDTH - 8 - lw));

        if (r == CED_MODE && !sel) {
            fg = ui_contactColour(ui_contacts.cur.mode);
        } else if (!sel && strcmp(fit, "-") == 0) {
            fg = color_dim;
        }
        gfx_print((point_t){ 4, (int16_t)(y + 3 + asc) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_RIGHT, fg, "%s", fit);
    }

    if (ui_contacts.typing)
        hint("OK done   P2 erase");
    notice();
}

#endif /* CONFIG_CONTACTS_DB */
