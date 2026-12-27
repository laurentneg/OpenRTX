/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <string.h>
#include "interfaces/cps_io.h"
#include "interfaces/delays.h"
#include "ui/ui_banks.h"
#include "ui/ui_default.h"
#include "ui/ui_theme.h"

/*
 * Banks made on the radio: what Menu > Banks adds to its list, the card
 * of one bank, the channel boxes of a bank and the bank boxes of a
 * channel. ui.c handles the keys.
 */

uiBanks_t ui_bnk;

#define ROW_H     13
#define NOTICE_MS 2500

#define grey      (ui_theme()->text_soft)
#define color_dim (ui_theme()->text_dim)

void ui_banksNotice(const char *text)
{
    ui_bnk.notice = text;
    ui_bnk.notice_end = getTick() + NOTICE_MS;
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

    if (ui_bnk.notice == NULL || getTick() > ui_bnk.notice_end)
        return;
    gfx_drawRect((point_t){ 0, (int16_t)y }, CONFIG_SCREEN_WIDTH, h,
                 color_orange, true);
    gfx_print((point_t){ 0, (int16_t)(y + 2 + gfx_getFontAscent(fs)) }, fs,
              TEXT_ALIGN_CENTER, color_black, "%s", ui_bnk.notice);
}

static void hint(const char *text)
{
    gfx_print((point_t){ 0, (int16_t)(CONFIG_SCREEN_HEIGHT - 3) },
              FONT_SIZE_6PT, TEXT_ALIGN_CENTER, color_dim, "%s", text);
}

/* 7 px box, ticked or not. */
static void box(uint16_t x, uint16_t y, bool on, color_t col)
{
    gfx_drawRect((point_t){ (int16_t)x, (int16_t)y }, 8, 8, col, false);
    if (on)
        gfx_drawRect((point_t){ (int16_t)(x + 2), (int16_t)(y + 2) }, 4, 4,
                     col, true);
}

void ui_drawBanksOverlay(uint8_t selected)
{
    if (ui_bnk.confirm_delete) {
        uint8_t pos = (uint8_t)(selected - 1);
        uint8_t slot = scan_banks_slot_at(&last_state.scan_banks, pos);
        uint16_t by = 44, bh = 44;
        char buf[16];

        if (slot >= SCAN_BANK_MAX)
            return;
        scan_bank_label(&last_state.scan_banks.b[slot], buf, sizeof(buf));
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_black, true);
        gfx_drawRect((point_t){ 10, (int16_t)by }, CONFIG_SCREEN_WIDTH - 20,
                     bh, color_red, false);
        gfx_print((point_t){ 0, (int16_t)(by + 18) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, color_white, "Delete %s?", buf);
        gfx_print((point_t){ 0, (int16_t)(by + 34) }, FONT_SIZE_6PT,
                  TEXT_ALIGN_CENTER, grey, "Channels stay");
    } else {
        /* Room under the list for one line? */
        uint8_t n = (uint8_t)(scan_banks_count(&last_state.scan_banks) + 1);

        if (layout.top_h + 3 + n * layout.menu_h + 10 < CONFIG_SCREEN_HEIGHT)
            hint("#=edit  P1=new  P2=del");
    }
    notice();
}

void ui_drawBankEdit(const char *typing)
{
    static const char *const labels[BKE_ROWS] = {
        "Label", "Channels", "Roaming", "Weak sig", "Save",
    };
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    char buf[24];

    title(ui_bnk.is_new ? "New bank" : "Bank", NULL);

    for (uint8_t r = 0; r < BKE_ROWS; r++) {
        uint16_t y = (uint16_t)(layout.top_h + 2 + r * ROW_H);
        bool sel = (r == ui_bnk.row);
        bool typing_here = sel && ui_bnk.typing && typing != NULL;
        color_t fg = (sel && !typing_here) ? color_black : color_white;

        if (sel)
            fg = ui_drawSelection((int16_t)y, ROW_H, typing_here);
        if (r == BKE_SAVE) {
            gfx_print((point_t){ 0, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                      TEXT_ALIGN_CENTER, sel ? fg : color_green,
                      "%s", labels[r]);
            continue;
        }
        textAt(4, (uint16_t)(y + 2 + asc), FONT_SIZE_8PT, fg, labels[r]);
        if (typing_here)
            snprintf(buf, sizeof(buf), "%s", typing);
        else if (r == BKE_LABEL)
            scan_bank_label(&ui_bnk.cur, buf, sizeof(buf));
        else if (r == BKE_ROAM)
        {
            uint32_t ms = scan_bank_roam_ms(scan_bank_roam(&ui_bnk.cur));

            if (ms == 0)
                snprintf(buf, sizeof(buf), "Off");
            else if (ms >= 60000)
                snprintf(buf, sizeof(buf), "%lu min",
                         (unsigned long)(ms / 60000));
            else
                snprintf(buf, sizeof(buf), "%lu s",
                         (unsigned long)(ms / 1000));
        }
        else if (r == BKE_WEAK)
            snprintf(buf, sizeof(buf), "%d dBm",
                     scan_bank_weak_dbm(scan_bank_weak(&ui_bnk.cur)));
        else
            snprintf(buf, sizeof(buf), "%u >", scan_bank_size(&ui_bnk.cur));
        gfx_print((point_t){ 4, (int16_t)(y + 2 + asc) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_RIGHT, fg, "%s", buf);
    }
    if (ui_bnk.row == BKE_ROAM || ui_bnk.row == BKE_WEAK)
        hint("OK: change  Roaming: trunk sites");
    else
        hint("OK on Channels: tick them");
    notice();
}

/* Rows that fit under the title, and the first one shown. */
static uint16_t window(uint16_t n, uint16_t pos, uint8_t *rows)
{
    uint16_t top = (uint16_t)(layout.top_h + 3);
    uint8_t r = (uint8_t)((CONFIG_SCREEN_HEIGHT - top - 10) / ROW_H);

    if (r == 0)
        r = 1;
    *rows = r;
    (void)n;
    return (pos >= r) ? (uint16_t)(pos - r + 1) : 0;
}

void ui_drawBankChannels(void)
{
    uint16_t top = (uint16_t)(layout.top_h + 3);
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    uint8_t rows;
    uint16_t first = window(ui_bnk.chk_n, ui_bnk.chk_pos, &rows);
    char lbl[12];
    char right[8];

    scan_bank_label(&ui_bnk.cur, lbl, sizeof(lbl));
    snprintf(right, sizeof(right), "%u", scan_bank_size(&ui_bnk.cur));
    title(lbl, right);

    if (ui_bnk.chk_n == 0)
        gfx_print((point_t){ 0, (int16_t)(top + 20) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, grey, "No channel");

    for (uint16_t r = first; r < ui_bnk.chk_n && r < first + rows; r++) {
        uint16_t y = (uint16_t)(top + (r - first) * ROW_H);
        uint16_t ch = ui_bnk.chk_ch[r];
        bool sel = (r == ui_bnk.chk_pos);
        color_t fg = sel ? color_black : color_white;
        channel_t c;
        char buf[28];

        if (sel)
            fg = ui_drawSelection((int16_t)y, ROW_H, false);
        box(4, (uint16_t)(y + 2), scan_bank_has(&ui_bnk.cur, ch), fg);
        if (cps_readChannel(&c, ch) == 0 && c.name[0] != '\0')
            snprintf(buf, sizeof(buf), "%03u %.16s", ch + 1, c.name);
        else
            snprintf(buf, sizeof(buf), "%03u", ch + 1);
        ui_fitText(buf, FONT_SIZE_8PT, CONFIG_SCREEN_WIDTH - 16 - 1);
        textAt(16, (uint16_t)(y + 1 + asc), FONT_SIZE_8PT, fg, buf);
    }
    notice();
}

void ui_drawChannelBanks(void)
{
    const scanBankTable_t *t = &last_state.scan_banks;
    uint8_t n = scan_banks_count(t);
    uint16_t top = (uint16_t)(layout.top_h + 3);
    uint16_t asc = gfx_getFontAscent(FONT_SIZE_8PT);
    uint8_t rows;
    uint8_t first = (uint8_t)window(n, ui_bnk.chk_pos, &rows);

    title("Banks", NULL);
    if (n == 0)
        gfx_print((point_t){ 0, (int16_t)(top + 20) }, FONT_SIZE_8PT,
                  TEXT_ALIGN_CENTER, grey, "No bank yet");

    for (uint8_t r = first; r < n && r < first + rows; r++) {
        uint16_t y = (uint16_t)(top + (r - first) * ROW_H);
        uint8_t slot = scan_banks_slot_at(t, r);
        bool sel = (r == ui_bnk.chk_pos);
        color_t fg = sel ? color_black : color_white;
        char buf[16];

        if (slot >= SCAN_BANK_MAX)
            break;
        if (sel)
            fg = ui_drawSelection((int16_t)y, ROW_H, false);
        box(4, (uint16_t)(y + 2), (ui_bnk.ce_mask & (1ul << slot)) != 0, fg);
        scan_bank_label(&t->b[slot], buf, sizeof(buf));
        ui_fitText(buf, FONT_SIZE_8PT, CONFIG_SCREEN_WIDTH - 16 - 1);
        textAt(16, (uint16_t)(y + 1 + asc), FONT_SIZE_8PT, fg, buf);
    }
    notice();
}

void ui_bankMaskText(uint32_t mask, char *buf, uint8_t len)
{
    const scanBankTable_t *t = &last_state.scan_banks;
    uint8_t n = 0;
    char first[12] = "";

    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++) {
        if (!(mask & (1ul << i)) || !t->b[i].used)
            continue;
        if (n == 0)
            scan_bank_label(&t->b[i], first, sizeof(first));
        n++;
    }
    if (n == 0)
        snprintf(buf, len, "None");
    else if (n == 1)
        snprintf(buf, len, "%s", first);
    else
        snprintf(buf, len, "%s +%u", first, n - 1);
}
