/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "interfaces/delays.h"
#include "ui/ui_default.h"
#include "ui/ui_apps.h"
#include "ui/ui_theme.h"
#ifdef CONFIG_APPS
#include "core/app_host.h"
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
#include "c62_codeplug_link.h"
#endif

#define grey (ui_theme()->text_soft)
#define color_dim (ui_theme()->text_dim)

#ifdef CONFIG_APPS
static appInfo_t apps[OAPP_SLOTS];
#endif
static uint8_t app_count;

void ui_appsRefresh(void)
{
#ifdef CONFIG_APPS
    app_count = app_host_scan(apps, OAPP_SLOTS);
#else
    app_count = 0;
#endif
}

uint8_t ui_appsCount(void)
{
    uint8_t n = app_count;

#ifdef CONFIG_C62_CODEPLUG_LINK
    n++;
#endif
    return n;
}

int ui_appsSlot(uint8_t index)
{
#ifdef CONFIG_APPS
    if (index < app_count)
        return apps[index].slot;
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
    if (index == app_count)
        return UI_APPS_PC_LINK;
#endif
    return -1;
}

int ui_appsEntryName(char *buf, uint8_t max_len, uint16_t index)
{
#ifdef CONFIG_APPS
    if (index < app_count) {
        snprintf(buf, max_len, "%s", apps[index].name);
        return 0;
    }
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
    if (index == app_count) {
        snprintf(buf, max_len, "PC link");
        return 0;
    }
#endif
    return -1;
}

static void textAt(int16_t x, int16_t base, fontSize_t fs, color_t col,
                   const char *s)
{
    gfx_print((point_t){ x, base }, fs, TEXT_ALIGN_LEFT, col, "%s", s);
}

#ifdef CONFIG_APPS

/* ------------------------------------------------ services of the table */

static color_t rgb(uint32_t v)
{
    color_t c = { (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v, 255 };

    return c;
}

static uint32_t packed(color_t c)
{
    return ((uint32_t)c.r << 16) | ((uint32_t)c.g << 8) | c.b;
}

static fontSize_t font_of(uint8_t f)
{
    return (f < FONT_SIZE_NUM) ? (fontSize_t)f : FONT_SIZE_6PT;
}

static void s_clear(void)
{
    gfx_clearScreen();
}

static void s_text(int16_t x, int16_t baseline, uint8_t font, uint8_t align,
                   uint32_t color, const char *s)
{
    textAlign_t a = TEXT_ALIGN_LEFT;

    if (s == NULL)
        return;
    if (align == OAPP_CENTER)
        a = TEXT_ALIGN_CENTER;
    else if (align == OAPP_RIGHT)
        a = TEXT_ALIGN_RIGHT;
    gfx_print((point_t){ x, baseline }, font_of(font), a, rgb(color), "%s",
              s);
}

static void s_fill(int16_t x, int16_t y, int16_t w, int16_t h,
                   uint32_t color)
{
    if (w <= 0 || h <= 0)
        return;
    gfx_drawRect((point_t){ x, y }, (uint16_t)w, (uint16_t)h, rgb(color),
                 true);
}

static uint8_t s_font_height(uint8_t font)
{
    return gfx_getFontHeight(font_of(font));
}

static uint8_t s_font_ascent(uint8_t font)
{
    return gfx_getFontAscent(font_of(font));
}

static uint32_t s_theme(uint8_t which)
{
    const ui_theme_t *t = ui_theme();

    switch (which) {
    case OAPP_THEME_SOFT:
        return packed(t->text_soft);
    case OAPP_THEME_DIM:
        return packed(t->text_dim);
    case OAPP_THEME_DIVIDER:
        return packed(t->divider);
    case OAPP_THEME_GOOD:
        return packed(color_green);
    case OAPP_THEME_WARN:
        return packed(color_orange);
    case OAPP_THEME_BAD:
        return packed(color_red);
    case OAPP_THEME_ACCENT:
        return 0x00C8FFu;
    default:
        return packed(t->text);
    }
}

static int16_t s_title(const char *title, const char *tag, uint32_t tag_rgb)
{
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              "%s", title != NULL ? title : "");
    if (tag != NULL && tag[0] != '\0')
        textAt(3, (int16_t)(layout.top_h - 4), FONT_SIZE_6PT, rgb(tag_rgb),
               tag);
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);
    return (int16_t)(layout.top_h + layout.hline_h + 1);
}

static uint32_t s_rx_freq(void)
{
    return (uint32_t)((int64_t)last_state.channel.rx_frequency
                      + last_state.app_rx_offset);
}

static const char *s_callsign(void)
{
    return last_state.settings.callsign;
}

void app_ui_services(oapp_host_t *h)
{
    h->screen_w = CONFIG_SCREEN_WIDTH;
    h->screen_h = CONFIG_SCREEN_HEIGHT;
    h->clear = s_clear;
    h->text = s_text;
    h->fill = s_fill;
    h->font_height = s_font_height;
    h->font_ascent = s_font_ascent;
    h->theme = s_theme;
    h->title = s_title;
    h->redraw = app_ui_redraw;
    h->rx_freq = s_rx_freq;
    h->callsign = s_callsign;
}

void ui_drawAppRun(void)
{
    if (app_host_running()) {
        app_host_draw();
        return;
    }
    gfx_clearScreen();
    s_title(app_host_name(), NULL, 0);
    textAt(3, (int16_t)(layout.top_h + 2 + gfx_getFontHeight(FONT_SIZE_8PT)),
           FONT_SIZE_8PT, grey, app_host_error());
}

#endif /* CONFIG_APPS */

#ifdef CONFIG_C62_CODEPLUG_LINK

void ui_drawCodeplug(void)
{
    const fontSize_t big = FONT_SIZE_8PT;
    const fontSize_t small = FONT_SIZE_6PT;
    const int16_t lh = (int16_t)gfx_getFontHeight(big);
    enum c62_cpl_status st;
    char a[28];
    int16_t y;
    const char *line;

    c62_codeplug_link_poll();
    st = c62_codeplug_link_status();
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              "PC link");
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);

    y = (int16_t)(layout.top_h + 2 + gfx_getFontAscent(big));
    switch (st) {
    case C62_CPL_WAIT:
        line = "Waiting for CHIRP";
        break;
    case C62_CPL_READING:
        line = "Reading...";
        break;
    case C62_CPL_WRITING:
        line = "Writing...";
        break;
    case C62_CPL_ACTIVE:
        line = "Linked";
        break;
    case C62_CPL_ERROR:
        line = "Error - retry";
        break;
    default:
        line = "Idle";
        break;
    }
    textAt(3, y, big, color_white, line);
    y = (int16_t)(y + lh);
    snprintf(a, sizeof(a), "%lu / %u KiB",
             (unsigned long)(c62_codeplug_link_progress() / 1024u),
             (unsigned)(C62_CPL_CODEPLUG_SPAN / 1024u));
    textAt(3, y, small, grey, a);
    y = (int16_t)(y + lh);
    snprintf(a, sizeof(a), "Frames %lu  CRC err %lu",
             (unsigned long)(c62_codeplug_link_frames() % 100000u),
             (unsigned long)(c62_codeplug_link_crc_errors() % 10000u));
    textAt(3, y, small, color_dim, a);
    y = (int16_t)(y + lh);
    textAt(3, y, small, color_dim, "Upload reboots radio");

    y = (int16_t)(CONFIG_SCREEN_HEIGHT - 3 - gfx_getFontHeight(small) - 2);
    gfx_drawHLine((int16_t)(y - gfx_getFontAscent(small) - 3), 1,
                  ui_theme()->divider);
    textAt(3, y, small, color_dim, "Esc: leave");
}

#endif /* CONFIG_C62_CODEPLUG_LINK */
