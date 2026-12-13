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
#ifdef CONFIG_SONDE
#include "rtx/sonde_rx.h"
#endif
#ifdef CONFIG_KISS_TNC
#include "rtx/kiss_tnc.h"
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
#include "c62_codeplug_link.h"
#endif

#define grey (ui_theme()->text_soft)
#define color_dim (ui_theme()->text_dim)

static const char *const app_names[] = {
#ifdef CONFIG_SONDE
    "Sonde M20",
#endif
#ifdef CONFIG_KISS_TNC
    "KISS TNC",
#endif
#ifdef CONFIG_C62_CODEPLUG_LINK
    "PC link",
#endif
    ""
};

int ui_appsEntryName(char *buf, uint8_t max_len, uint8_t index)
{
    if (index >= APP_ITEM_COUNT)
        return -1;
    snprintf(buf, max_len, "%s", app_names[index]);
    return 0;
}

#if defined(CONFIG_SONDE) || defined(CONFIG_KISS_TNC) || \
    defined(CONFIG_C62_CODEPLUG_LINK)

static void textAt(int16_t x, int16_t base, fontSize_t fs, color_t col,
                   const char *s)
{
    gfx_print((point_t){ x, base }, fs, TEXT_ALIGN_LEFT, col, "%s", s);
}

static void textRight(int16_t base, fontSize_t fs, color_t col, const char *s)
{
    gfx_print((point_t){ 0, base }, fs, TEXT_ALIGN_RIGHT, col, "%s", s);
}

/* The RX frequency of the app, "430.0000 MHz". */
static void freqText(char *buf, size_t len)
{
    uint32_t f = (uint32_t)((int64_t)last_state.channel.rx_frequency
                            + last_state.app_rx_offset);

    if (last_state.app_rx_offset != 0)
        snprintf(buf, len, "%lu.%04lu %+ldk", (unsigned long)(f / 1000000u),
                 (unsigned long)((f % 1000000u) / 100u),
                 (long)(last_state.app_rx_offset / 1000));
    else
        snprintf(buf, len, "%lu.%04lu MHz", (unsigned long)(f / 1000000u),
                 (unsigned long)((f % 1000000u) / 100u));
}

#endif

#ifdef CONFIG_SONDE

/* "48.8000N" from centi-arcseconds (360000 a degree), 4 decimals. */
static void coord(char *buf, size_t len, int32_t cas, char pos, char neg)
{
    uint32_t u = (uint32_t)(cas < 0 ? -(int64_t)cas : cas);
    uint32_t deg = u / 360000u;
    uint32_t frac =
        (uint32_t)(((uint64_t)(u % 360000u) * 10000u + 180000u) / 360000u);

    if (frac >= 10000u) {
        deg++;
        frac -= 10000u;
    }
    snprintf(buf, len, "%lu.%04lu%c", (unsigned long)deg, (unsigned long)frac,
             cas < 0 ? neg : pos);
}

void ui_drawSonde(void)
{
    const fontSize_t big = FONT_SIZE_8PT;
    const fontSize_t small = FONT_SIZE_6PT;
    const int16_t lh = (int16_t)gfx_getFontHeight(big);
    sondeStatus_t st;
    char a[24], b[24];
    int16_t y;

    sonde_rx_get(&st);
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              "Sonde M20");
    if (sonde_rx_serial())
        textAt(3, (int16_t)(layout.top_h - 4), small, color_green, "SER");
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);

    y = (int16_t)(layout.top_h + 2 + gfx_getFontAscent(big));
    if (st.frames == 0) {
        textAt(3, y, big, grey, "Waiting for a frame");
        y = (int16_t)(y + lh);
        textAt(3, y, small, color_dim, "Set the VFO on the sonde first");
    } else {
        const sonde_info_t *in = &st.info;
        bool fresh = sonde_rx_active();

        textAt(3, y, big, fresh ? color_white : grey, in->id);
        y = (int16_t)(y + lh);
        if (in->flags & SONDE_HAS_POS) {
            coord(a, sizeof(a), in->latS, 'N', 'S');
            coord(b, sizeof(b), in->lonS, 'E', 'W');
            textAt(3, y, big, color_white, a);
            textRight(y, big, color_white, b);
        } else {
            textAt(3, y, big, grey, "No GPS fix");
        }
        y = (int16_t)(y + lh);
        snprintf(a, sizeof(a), "Alt %ld m", (long)in->alt_m);
        textAt(3, y, big, color_white, a);
        if (in->flags & SONDE_HAS_VEL) {
            int v = in->vs_dm;

            snprintf(b, sizeof(b), "VS %c%d.%d", v < 0 ? '-' : '+', abs(v) / 10,
                     abs(v) % 10);
            textRight(y, big, color_white, b);
        }
        y = (int16_t)(y + lh);
        if (in->flags & SONDE_HAS_VEL) {
            snprintf(a, sizeof(a), "HS %u m/s", (unsigned)in->hs_ms);
            snprintf(b, sizeof(b), "Hdg %u", sonde_heading(in));
            textAt(3, y, big, color_white, a);
            textRight(y, big, color_white, b);
        }
        y = (int16_t)(y + lh);
        a[0] = '\0';
        b[0] = '\0';
        if (in->flags & SONDE_HAS_TEMP) {
            int t = in->temp_c10;

            snprintf(a, sizeof(a), "T %s%d.%dC", t < 0 ? "-" : "", abs(t) / 10,
                     abs(t) % 10);
        }
        if ((in->flags & SONDE_HAS_RH) && in->rh <= 100)
            snprintf(b, sizeof(b), "RH %u%%", (unsigned)in->rh);
        textAt(3, y, big, color_white, a);
        textRight(y, big, color_white, b);
    }

    /* Footer: frequency, offset, RSSI, frames, age of the last one. */
    y = (int16_t)(CONFIG_SCREEN_HEIGHT - 3 - gfx_getFontHeight(small) - 2);
    gfx_drawHLine((int16_t)(y - gfx_getFontAscent(small) - 3), 1,
                  ui_theme()->divider);
    freqText(a, sizeof(a));
    textAt(3, y, small, color_white, a);
    snprintf(b, sizeof(b), "%d dBm", (int)rtx_getRssi());
    textRight(y, small, color_white, b);
    y = (int16_t)(y + gfx_getFontHeight(small) + 2);
    if (st.frames == 0)
        snprintf(a, sizeof(a), "Frames 0");
    else {
        long long age = (getTick() - st.last) / 1000;

        if (age > 999)
            age = 999;
        snprintf(a, sizeof(a), "Frames %lu, %ds ago",
                 (unsigned long)(st.frames % 100000u), (int)age);
    }
    textAt(3, y, small, grey, a);
    textRight(y, small, color_dim, "6:serial");
}

#endif /* CONFIG_SONDE */

#ifdef CONFIG_KISS_TNC

void ui_drawKiss(void)
{
    const fontSize_t big = FONT_SIZE_8PT;
    const fontSize_t small = FONT_SIZE_6PT;
    const int16_t lh = (int16_t)gfx_getFontHeight(big);
    kissStatus_t st;
    char a[28], b[16];
    int16_t y;
    const char *cap;
    color_t capc;

    kiss_tnc_get(&st);
    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER, color_white,
              "KISS TNC");
    if (st.sending) {
        cap = "TX";
        capc = color_red;
    } else {
        cap = "SER";
        capc = color_green;
    }
    textAt(3, (int16_t)(layout.top_h - 4), small, capc, cap);
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);

    y = (int16_t)(layout.top_h + 2 + gfx_getFontAscent(big));
    snprintf(a, sizeof(a), "RX %lu", (unsigned long)(st.rx % 100000u));
    snprintf(b, sizeof(b), "TX %lu", (unsigned long)(st.tx % 100000u));
    textAt(3, y, big, color_white, a);
    textRight(y, big, color_white, b);
    y = (int16_t)(y + lh);
    if (st.call[0] != '\0') {
        snprintf(b, sizeof(b), "%d dBm", (int)st.rssi);
        textAt(3, y, big, color_white, st.call);
        textRight(y, big, grey, b);
    } else {
        textAt(3, y, big, grey, "Nothing heard yet");
    }
    y = (int16_t)(y + lh);
    if (kiss_tnc_rxOnly())
        textAt(3, y, big, color_orange, "RX only");
    if (st.dropped != 0) {
        snprintf(b, sizeof(b), "Not sent %lu",
                 (unsigned long)(st.dropped % 10000u));
        textRight(y, big, color_orange, b);
    }
    y = (int16_t)(y + lh);
    if (st.host_bytes == 0)
        snprintf(a, sizeof(a), "%lu Bd  host: nothing yet",
                 (unsigned long)kiss_tnc_baud());
    else
        snprintf(a, sizeof(a), "%lu Bd  host: %lu B",
                 (unsigned long)kiss_tnc_baud(),
                 (unsigned long)(st.host_bytes % 10000000u));
    textAt(3, y, small, grey, a);
    if (st.line_err != 0) {
        snprintf(b, sizeof(b), "err %lu",
                 (unsigned long)(st.line_err % 10000u));
        textRight(y, small, color_orange, b);
    }

    y = (int16_t)(CONFIG_SCREEN_HEIGHT - 3 - gfx_getFontHeight(small) - 2);
    gfx_drawHLine((int16_t)(y - gfx_getFontAscent(small) - 3), 1,
                  ui_theme()->divider);
    freqText(a, sizeof(a));
    textAt(3, y, small, color_white, a);
    snprintf(b, sizeof(b), "%d dBm", (int)rtx_getRssi());
    textRight(y, small, color_white, b);
    y = (int16_t)(y + gfx_getFontHeight(small) + 2);
    textAt(3, y, small, color_dim, "2:test 3:RX only 4:baud");
}

#endif /* CONFIG_KISS_TNC */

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
