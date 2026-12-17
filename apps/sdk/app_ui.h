/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef APP_UI_H
#define APP_UI_H

/*
 * Screen helpers shared by the apps, so they look like the firmware's
 * own screens: text at the left and right margins, and the footer with
 * the receive frequency and the RSSI.
 */

#include "oapp.h"

static inline void ui_left(int16_t y, uint8_t font, uint32_t rgb, const char *s)
{
    oapp_host->text(3, y, font, OAPP_LEFT, rgb, s);
}

static inline void ui_right(int16_t y, uint8_t font, uint32_t rgb,
                            const char *s)
{
    oapp_host->text(0, y, font, OAPP_RIGHT, rgb, s);
}

/** First baseline of the footer (two 6 pt lines at the bottom). */
static inline int16_t ui_footerTop(void)
{
    const oapp_host_t *h = oapp_host;

    return (int16_t)(h->screen_h - 3 - h->font_height(OAPP_FONT_6PT) - 2
                     - h->font_ascent(OAPP_FONT_6PT) - 3);
}

/**
 * Footer: a line, the RX frequency (with the app's offset) and the RSSI,
 * then line2 at the left and keys at the right.
 */
static inline void ui_footer(const char *line2, const char *keys)
{
    const oapp_host_t *h = oapp_host;
    const uint8_t sm = OAPP_FONT_6PT;
    uint32_t f = h->rx_freq();
    int32_t off = h->rx_offset();
    char a[24], b[12];
    int16_t y = (int16_t)(h->screen_h - 3 - h->font_height(sm) - 2);

    h->fill(0, (int16_t)(y - h->font_ascent(sm) - 3), h->screen_w, 1,
            h->theme(OAPP_THEME_DIVIDER));
    if (off != 0)
        snprintf(a, sizeof(a), "%lu.%04lu %+ldk", (unsigned long)(f / 1000000u),
                 (unsigned long)((f % 1000000u) / 100u), (long)(off / 1000));
    else
        snprintf(a, sizeof(a), "%lu.%04lu MHz", (unsigned long)(f / 1000000u),
                 (unsigned long)((f % 1000000u) / 100u));
    ui_left(y, sm, h->theme(OAPP_THEME_TEXT), a);
    snprintf(b, sizeof(b), "%d dBm", (int)h->rssi());
    ui_right(y, sm, h->theme(OAPP_THEME_TEXT), b);
    y = (int16_t)(y + h->font_height(sm) + 2);
    if (line2 != NULL)
        ui_left(y, sm, h->theme(OAPP_THEME_SOFT), line2);
    if (keys != NULL)
        ui_right(y, sm, h->theme(OAPP_THEME_DIM), keys);
}

#endif /* APP_UI_H */
