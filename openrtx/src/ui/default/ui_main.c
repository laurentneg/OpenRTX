/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * 
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/chan_plans.h"
#include "core/fm_tone.h"
#include "core/mem_list.h"
#include "core/scan.h"
#include "core/roam.h"
#include "ui/ui_theme.h"
#include "interfaces/platform.h"
#include "interfaces/cps_io.h"
#include "interfaces/delays.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdint.h>
#include "ui/ui_default.h"
#include "ui/ui_contacts.h"
#include <string.h>
#include "ui/ui_strings.h"
#include "core/utils.h"
#include "core/dual_watch.h"
#include "core/freq_dir.h"
#include "core/freq_step.h"
#include "core/spectrum.h"
#include "core/close_call.h"
#include "core/freq_limits.h"
#include "rtx/rtx.h"
#include "ui/utils.h"
#ifdef CONFIG_DMR
#include "protocols/DMR/DmrStatus.h"

static void _ui_dmrTxFields(const channel_t *ch, uint8_t *flags,
                            uint32_t *tg);
#endif
#ifdef CONFIG_P25_RX
#include "protocols/P25/P25Status.h"
#endif
#ifdef PLATFORM_LINUX
#include "emulator_call.h"
#endif
#ifdef CONFIG_DVAUTO
#include "rtx/dv_auto.h"

/* Name of what the Auto mode is receiving now, or NULL. */
static const char *_ui_autoHeard(void)
{
    /* A DMR call handed to the DMR receiver */
    if (rtx_autoDmr())
        return "DMR";
    /* ... an M17 call to the M17 receiver */
    if (rtx_autoM17())
        return "M17";
    /* ... a P25 call to the P25 receiver */
    if (rtx_autoP25())
        return "P25";
    switch (dv_link_auto_heard())
    {
        case DV_HEARD_DSTAR:
            return currentLanguage->dstar;
        case DV_HEARD_NXDN:
            return currentLanguage->nxdn;
        case DV_HEARD_YSF:
            return currentLanguage->ysf;
        case DV_HEARD_DMR:
            return "DMR";
        case DV_HEARD_FM:
            return "FM";
        default:
            return NULL;
    }
}
#endif
#ifdef CONFIG_TETRA
#include "protocols/TETRA/TetraStatus.h"

/* An SDS text stays on the main screen this long */
#define TETRA_SDS_SHOW_MS 30000

/*
 * Text beside a symbol keeps this far from where gfx_drawSymbol() says the
 * symbol ends: the symbol bitmaps are wider than their advance (13 against
 * 9 pixels at 8 pt), and a gap keeps the two apart.
 */
#define TETRA_SYMBOL_GAP 6

/**
 * Print, centred on a line, the first of several texts that fits clear of a
 * left margin and the same margin on the right, measured in the font; the
 * last one is printed in any case. gfx_print() does not clip: text wider
 * than the screen wraps onto the line below.
 *
 * @param pos: line position.
 * @param font: font.
 * @param left: left margin, pixels.
 * @param texts: candidate texts, longest first.
 * @param n: number of candidates.
 */
static void _ui_printFit(point_t pos, fontSize_t font, uint16_t left,
                         const char *const *texts, size_t n)
{
    uint16_t avail = 0;
    if (CONFIG_SCREEN_WIDTH > 2 * left)
        avail = CONFIG_SCREEN_WIDTH - 2 * left;

    size_t i = 0;
    while (i + 1 < n && gfx_getTextWidth(font, texts[i]) > avail)
        i++;
    gfx_print(pos, font, TEXT_ALIGN_CENTER, color_white, "%s", texts[i]);
}

/**
 * Draw a symbol at the left of a line and centre a text clear of it.
 */
static void _ui_printWithSymbol(point_t pos, symbolSize_t symSize,
                                symbol_t symbol, fontSize_t font,
                                const char *const *texts, size_t n)
{
    point_t end = gfx_drawSymbol(pos, symSize, TEXT_ALIGN_LEFT, color_white,
                                 symbol);
    _ui_printFit(pos, font, end.x + TETRA_SYMBOL_GAP, texts, n);
}

/**
 * Format an SSI, or a dash if it is not known.
 */
static void _ui_formatSsi(char *buf, size_t size, const char *prefix,
                          uint32_t ssi)
{
    if (ssi != 0)
        snprintf(buf, size, "%s%lu", prefix, (unsigned long)ssi);
    else
        snprintf(buf, size, "%s-", prefix);
}

/**
 * Check whether a TETRA call takes over the main screen.
 */
static bool _ui_tetraCallShown(const struct tetraStatus *ts)
{
    return ts->sync && ts->call;
}

/**
 * TETRA direct mode: how the channel is relayed, and the network.
 */
static void _ui_formatDmo(char *buf, size_t len, const struct tetraStatus *ts)
{
    static const char *const relays[] = { "Direct", "Repeater", "Gateway",
                                          "Rep/Gate" };
    if (ts->relay == 0)
        snprintf(buf, len, "DMO %s", relays[0]);
    else
        snprintf(buf, len, "%s %u", relays[ts->relay & 3], ts->relayAddr);
}

/**
 * TETRA cell or call information, from line 1 to line 4 during a call,
 * on line 2 otherwise.
 */
static void _ui_drawTetraInfo(void)
{
    struct tetraStatus ts;
    tetra_getStatus(&ts);
    const uint16_t pad = layout.horizontal_pad;
    char a[32], b[32], c[32];

    if (_ui_tetraCallShown(&ts)) {
        // Talking party
        _ui_formatSsi(a, sizeof(a), "", ts.talker);
        const char *talker[] = { a };
        _ui_printWithSymbol(layout.line1_pos, layout.line1_symbol_size,
                            SYMBOL_CALL_MADE, layout.line1_font, talker, 1);

        // Called group or individual
        _ui_formatSsi(a, sizeof(a), ts.callGroup ? "G " : "", ts.callDst);
        const char *called[] = { a };
        _ui_printWithSymbol(layout.line2_pos, layout.line2_symbol_size,
                            SYMBOL_CALL_RECEIVED, layout.line2_font, called,
                            1);

        // Cell, without a symbol: the text is too wide to go beside one
        if (ts.dmo) {
            _ui_formatDmo(b, sizeof(b), &ts);
            snprintf(a, sizeof(a), "%.16s %u-%u", b,
                     (unsigned)(ts.dmoMni >> 14),
                     (unsigned)(ts.dmoMni & 0x3fff));
            if (ts.dmoMni == 0)
                memcpy(a, b, sizeof(a));
        } else {
            snprintf(a, sizeof(a), "%u-%u LA %u", ts.mcc, ts.mnc, ts.la);
            snprintf(b, sizeof(b), "%u-%u", ts.mcc, ts.mnc);
        }
        const char *cell[] = { a, b };
        _ui_printFit(layout.line3_pos, layout.line3_font, pad, cell, 2);

        // Call state
        if (ts.callEncrypted) {
            const char *enc[] = { "Encrypted" };
            _ui_printWithSymbol(layout.line4_pos, layout.line4_symbol_size,
                                SYMBOL_LOCK, layout.line4_font, enc, 1);
        } else {
            const char *voice[] = { ts.voice ? "Voice" : "Idle" };
            _ui_printFit(layout.line4_pos, layout.line4_font, pad, voice, 1);
        }
        return;
    }

    /* Idle cell identity, same lines as before the dual-watch layout. */
    if (!ts.sync) {
        const char *searching[] = { "T searching" };
        _ui_printFit(layout.line2_pos, layout.line2_font, pad, searching, 1);
        return;
    }

    if (ts.dmo) {
        _ui_formatDmo(b, sizeof(b), &ts);
        snprintf(a, sizeof(a), "T %.16s", b);
        const char *channel[] = { a, b };
        _ui_printFit(layout.line2_pos, layout.line2_font, pad, channel, 2);
        return;
    }

    /* No symbol: centred, the cell text reaches the left edge (as in M17) */
    if (ts.sysinfo) {
        const char *enc = ts.airEncryption ? " enc" : "";
        snprintf(a, sizeof(a), "T %u-%u LA %u%s", ts.mcc, ts.mnc, ts.la, enc);
        snprintf(b, sizeof(b), "T %u-%u%s", ts.mcc, ts.mnc, enc);
        snprintf(c, sizeof(c), "T %u-%u", ts.mcc, ts.mnc);
        const char *cell[] = { a, b, c };
        _ui_printFit(layout.line2_pos, layout.line2_font, pad, cell, 3);
    } else {
        snprintf(a, sizeof(a), "T %u-%u CC %u", ts.mcc, ts.mnc,
                 ts.colourCode);
        snprintf(b, sizeof(b), "T %u-%u", ts.mcc, ts.mnc);
        const char *cell[] = { a, b };
        _ui_printFit(layout.line2_pos, layout.line2_font, pad, cell, 2);
    }
}

/**
 * TETRA line 1 in VFO mode, when no call is shown: the last SDS (scrolling)
 * or the demodulator quality.
 */
static void _ui_drawTetraLine1(ui_state_t *ui_state)
{
    struct tetraStatus ts;
    tetra_getStatus(&ts);
    const uint16_t pad = layout.horizontal_pad;

    if (_ui_tetraCallShown(&ts))
        return;

    long long now = getTick();
    if (ts.sdsSrc != 0 && now - ts.sdsTime < TETRA_SDS_SHOW_MS) {
        char text[96];
        char msg[14];
        snprintf(text, sizeof(text), "%lu: %s   ", (unsigned long)ts.sdsSrc,
                 ts.sds);
        scrollTextPeek(text, msg, sizeof(msg),
                       ui_state->m17_meta_text_scroll_position);
        if (now - ui_state->m17_meta_text_last_scroll_tick >= 100) {
            scrollTextAdvance(text, sizeof(msg),
                              &ui_state->m17_meta_text_scroll_position);
            ui_state->m17_meta_text_last_scroll_tick = now;
        }
        /* Wide characters: show fewer of them */
        size_t len = strlen(msg);
        while (len > 1
               && gfx_getTextWidth(FONT_SIZE_5PT, msg)
                      > CONFIG_SCREEN_WIDTH - 2 * pad)
            msg[--len] = '\0';
        gfx_print(layout.line1_pos, FONT_SIZE_5PT, TEXT_ALIGN_CENTER,
                  color_white, "%s", msg);
        return;
    }

    /* The demodulator figures are in the log, not on the screen. */
    ui_state->m17_meta_text_scroll_position = 0;
}

/* Last TETRA cell heard on a frequency, kept while the other side is on */
static struct
{
    bool   valid;
    freq_t freq;
    char   text[28];
}
tetra_cell_seen[2];

/*
 * What the TETRA receiver of a dual-watch panel hears:
 * the call, the cell (also once the radio listens to the other side), or
 * the search while the side is listened to. Empty for another mode.
 */
static void _ui_tetraLiveText(char *buf, size_t len, const channel_t *ch,
                              bool live, bool is_a)
{
    struct tetraStatus ts;
    rtxStatus_t rs;
    unsigned k = is_a ? 0 : 1;
    bool cached;

    buf[0] = '\0';
    if (ch->mode != OPMODE_TETRA)
        return;
    cached = tetra_cell_seen[k].valid &&
             tetra_cell_seen[k].freq == ch->rx_frequency;
    rs = *rtx_getStatus();
    /* Until the receiver is on this channel, the status is the other's */
    if (!live || rs.opMode != OPMODE_TETRA ||
        rs.rxFrequency != ch->rx_frequency)
    {
        if (cached)
            sniprintf(buf, len, "%s", tetra_cell_seen[k].text);
        return;
    }
    tetra_getStatus(&ts);
    if (ts.sync && ts.call)
    {
        if (ts.callDst != 0)
            sniprintf(buf, len, "%s %lu%s", ts.callGroup ? "G" : "To",
                      (unsigned long) ts.callDst, ts.voice ? " Voice" : "");
        else
            sniprintf(buf, len, "%s", ts.voice ? "Voice" : "Call");
        return;
    }
    if (ts.sync && (ts.dmo || ts.cell))
    {
        if (ts.dmo)
            _ui_formatDmo(buf, len, &ts);
        else if (ts.sysinfo)
            sniprintf(buf, len, "%u-%u LA %u", (unsigned) ts.mcc,
                      (unsigned) ts.mnc, (unsigned) ts.la);
        else
            sniprintf(buf, len, "%u-%u CC %u", (unsigned) ts.mcc,
                      (unsigned) ts.mnc, (unsigned) ts.colourCode);
        tetra_cell_seen[k].valid = true;
        tetra_cell_seen[k].freq = ch->rx_frequency;
        sniprintf(tetra_cell_seen[k].text, sizeof(tetra_cell_seen[k].text),
                  "%s", buf);
    }
    else if (cached)
        sniprintf(buf, len, "%s", tetra_cell_seen[k].text);
    else if (ts.sync)
        sniprintf(buf, len, "Sync");
    else
        sniprintf(buf, len, "Searching");
}
#endif

/**
 * Check whether the current mode shows a call instead of the frequency.
 */
static bool _ui_callShown(void)
{
#ifdef PLATFORM_LINUX
    {
        uint8_t mode;
        char text[4];

        if (emulator_fakeCall(&mode, text, sizeof(text)))
            return true;
    }
#endif
#ifdef CONFIG_M17
    rtxStatus_t status = *rtx_getStatus();
    if (((status.opMode == OPMODE_M17) || rtx_autoM17()) && status.lsfOk)
        return true;
#endif
#ifdef CONFIG_TETRA
    if (last_state.channel.mode == OPMODE_TETRA) {
        struct tetraStatus ts;
        tetra_getStatus(&ts);
        return _ui_tetraCallShown(&ts);
    }
#endif
#ifdef CONFIG_P25_RX
    /*
     * P25 receives with its own receiver (OpMode_P25), which publishes
     * no dv_rx: the call shown comes from its status, as on the card.
     */
    if (last_state.channel.mode == OPMODE_P25 ||
        (last_state.channel.mode == OPMODE_AUTO && rtx_autoP25())) {
        struct p25Status ps;

        p25_getStatus(&ps);
        return p25_shownCall(&ps, getTick()) != NULL;
    }
#endif
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
    if (last_state.channel.mode == OPMODE_DSTAR ||
        last_state.channel.mode == OPMODE_NXDN ||
        last_state.channel.mode == OPMODE_DPMR ||
        last_state.channel.mode == OPMODE_YSF ||
        last_state.channel.mode == OPMODE_DMR
#ifdef CONFIG_DVAUTO
        || last_state.channel.mode == OPMODE_AUTO
#endif
        ) {
        rtxStatus_t st = *rtx_getStatus();

        /* Who is transmitting, the same way M17 takes the screen. */
        if (st.dv_synced && st.dv_rx[0] != '\0')
            return true;
    }
#endif
    return false;
}
#include "core/messages.h"

void _ui_drawMainBackground()
{
    // Print top bar line of hline_h pixel height
    gfx_drawHLine(layout.top_h, layout.hline_h, ui_theme()->divider);
    // Print bottom bar line of 1 pixel height
    gfx_drawHLine(CONFIG_SCREEN_HEIGHT - layout.bottom_h - 1, layout.hline_h,
                  ui_theme()->divider);
}

/* Height of the compact header bar, divider excluded. */
#define COMPACT_TOP_H 11

/*
 * The compact header replaces the top bar and the bottom S-meter on the
 * VFO and memory screens only. Menus, the spectrum and the macro menu
 * keep the full layout.
 */
static bool _ui_headerCompact(void)
{
    uint8_t scr = last_state.ui_screen;

    if (!ui_headerCompactWanted())
        return false;
    return scr == MAIN_VFO || scr == MAIN_MEM || scr == MAIN_VFO_INPUT;
}

/* First free row under the header of a main screen. */
static uint16_t _ui_mainAreaTop(void)
{
    return _ui_headerCompact() ? (uint16_t)(COMPACT_TOP_H + 1)
                               : layout.top_h;
}

/* Row under the last one free above the bottom S-meter. */
static uint16_t _ui_mainAreaBottom(void)
{
    if (_ui_headerCompact())
        return CONFIG_SCREEN_HEIGHT;
    return (uint16_t)(CONFIG_SCREEN_HEIGHT - layout.bottom_h -
                      layout.bottom_pad);
}

/* FM as shown on the main screen, by its bandwidth. */
static const char *_ui_fmName(uint8_t bw)
{
    if (bw == BW_12_5)
        return "NFM";
    return (bw == BW_6_25) ? "FM6.25" : "FM";
}

/* Short mode name for the compact header badge. */
static const char *_ui_modeBadge(const channel_t *ch)
{
    switch (ch->mode)
    {
        case OPMODE_FM:
            return _ui_fmName(ch->bandwidth);
        case OPMODE_AM:
            return "AM";
        case OPMODE_USB:
            return "USB";
        case OPMODE_LSB:
            return "LSB";
#ifdef CONFIG_M17
        case OPMODE_M17:
            return "M17";
#endif
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            return "TETRA";
#endif
#ifdef CONFIG_DSTAR
        case OPMODE_DSTAR:
            return "DSTR";
#endif
#ifdef CONFIG_NXDN
        case OPMODE_NXDN:
            return "NXDN";
#endif
#ifdef CONFIG_YSF
        case OPMODE_YSF:
            return "C4FM";
#endif
#ifdef CONFIG_DPMR
        case OPMODE_DPMR:
            return "dPMR";
#endif
#ifdef CONFIG_DMR
        case OPMODE_DMR:
            return "DMR";
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            return "P25";
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
            return "AUTO";
#endif
        default:
            return "---";
    }
}

/* "S0".."S9", then "S9+10", "S9+20"... in 10 dB steps. */
static void _ui_formatSlevel(char *buf, size_t len, rssi_t rssi)
{
    uint8_t s = rssiToSlevel(rssi);

    if (s >= 10 && rssi >= -63)
        sniprintf(buf, len, "S9+%d", (int)(((rssi + 73) / 10) * 10));
    else if (s > 9)
        sniprintf(buf, len, "S9");
    else
        sniprintf(buf, len, "S%u", (unsigned)s);
}

/*
 * Whether the squelch level applies to a mode. FM, AM and sideband
 * open on it; Auto needs a carrier before it looks for a mode. The
 * digital modes have no squelch: their receivers run all the time and
 * stay silent until they decode a call.
 */
bool ui_modeHasSquelch(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_FM:
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
#endif
            return true;
        default:
            return false;
    }
}

/*
 * Compact S-meter: eight rising bars, white up to S9 and red above,
 * then the S value. In FM-type modes a yellow line under the bars
 * shows the squelch level, as the bar of the full meter does. The S
 * value ends before right: S9+20 becomes +20 when the room is short,
 * and nothing is written when that does not fit either.
 */
static void _ui_drawMiniSmeter(uint16_t x, uint16_t h, rssi_t rssi,
                               bool show_sql, uint16_t right)
{
    /* S-level that lights each bar. */
    static const uint8_t lit_at[8] = { 1, 3, 5, 7, 8, 9, 10, 11 };
    const uint16_t bar_w = 3;
    const uint16_t gap = 1;
    const uint16_t bars_h = (uint16_t)(h - 2);
    uint8_t s = rssiToSlevel(rssi);
    char txt[8];
    const char *val = txt;

    for (uint8_t i = 0; i < 8; i++)
    {
        uint16_t bh = (uint16_t)(2 + (bars_h - 2) * i / 7);
        point_t o = { (int16_t)(x + i * (bar_w + gap)),
                      (int16_t)(1 + bars_h - bh) };
        color_t col = ui_theme()->fill_dim;

        if (s >= lit_at[i])
            col = (lit_at[i] > 9) ? ui_theme()->meter_hot : color_white;
        gfx_drawRect(o, bar_w, bh, col, true);
    }

    if (show_sql)
    {
        uint16_t meter_w = (uint16_t)(8 * (bar_w + gap) - gap);
        uint16_t sql_w = (uint16_t)(meter_w * last_state.settings.sqlLevel /
                                    SLEVEL_MAX);

        if (sql_w > 0)
            gfx_drawRect((point_t){ (int16_t)x, (int16_t)(h - 1) },
                         sql_w, 1, yellow_fab413, true);
    }

    x = (uint16_t)(x + 8 * (bar_w + gap) + 2);
    _ui_formatSlevel(txt, sizeof(txt), rssi);
    if (x + gfx_getTextWidth(FONT_SIZE_6PT, val) > right &&
        strchr(txt, '+') != NULL)
        val = strchr(txt, '+');
    if (x + gfx_getTextWidth(FONT_SIZE_6PT, val) > right)
        return;
    gfx_print((point_t){ (int16_t)x,
                         (int16_t)(1 + gfx_getFontAscent(FONT_SIZE_6PT)) },
              FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
              (s > 9) ? ui_theme()->meter_hot : color_white, "%s", val);
}

/*
 * Lightning bolt left of the battery while the charger is connected: yellow
 * during the charge, green once the battery is full.
 *
 * @return x left of the bolt.
 */
static uint16_t _ui_drawChargeBolt(uint16_t right, uint16_t top, uint16_t h)
{
    uint16_t x = (uint16_t)(right - 8);
    int16_t mid = (int16_t)(top + h / 2);
    int16_t bot = (int16_t)(top + h - 1);

    color_t col = last_state.charged ? ui_theme()->rx : yellow_fab413;

    if (!last_state.charging)
        return right;
    /* Down-left, across to the right, down-left again: a bolt. */
    for (int16_t d = 0; d < 2; d++)
    {
        gfx_drawLine((point_t){ (int16_t)(x + 4 + d), (int16_t)top },
                     (point_t){ (int16_t)(x + 1 + d), mid }, col);
        gfx_drawLine((point_t){ (int16_t)(x + 5 - d), mid },
                     (point_t){ (int16_t)(x + 2 - d), bot }, col);
    }
    gfx_drawLine((point_t){ (int16_t)(x + 1), mid },
                 (point_t){ (int16_t)(x + 5), mid }, col);
    return (uint16_t)(x - 2);
}

/*
 * Flags of the top line: DW while dual watch alternates the receiver
 * (Recv, not Disp), R or M while the focused VFO is in reverse or mono
 * (core/freq_dir.h). The spectrum uses neither.
 */
static bool _ui_dwFlag(void)
{
    return last_state.ui_screen != MAIN_SPECTRUM &&
           last_state.settings.dual_watch == DW_RECV;
}

/* DW, narrow letters cut out of a small box with rounded corners. */
#define DW_ICON_W 11
#define DW_ICON_H 9
static void _ui_drawDwIcon(int16_t x, int16_t y)
{
    /* One row a word, bit 10 the left column */
    static const uint16_t rows[DW_ICON_H] = {
        0x3FE, // .#########.
        0x4DD, // #..##.###.#
        0x55D, // #.#.#.###.#
        0x55D, // #.#.#.###.#
        0x555, // #.#.#.#.#.#
        0x555, // #.#.#.#.#.#
        0x549, // #.#.#..#..#
        0x4DD, // #..##.###.#
        0x3FE, // .#########.
    };

    for (int16_t r = 0; r < DW_ICON_H; r++)
        for (int16_t c = 0; c < DW_ICON_W; c++)
            if (rows[r] & (1u << (DW_ICON_W - 1 - c)))
                gfx_setPixel((point_t){ (int16_t)(x + c), (int16_t)(y + r) },
                             color_white);
}

static const char *_ui_dirFlag(void)
{
    bool side_b = last_state.settings.dual_watch ? last_state.dw_focus_b
                                                 : last_state.dw_side_b;

    if (last_state.ui_screen == MAIN_SPECTRUM)
        return NULL;
    switch (freq_dir_get(side_b))
    {
        case FREQ_DIR_REVERSE:
            return "R";
        case FREQ_DIR_MONO:
            return "M";
        default:
            return NULL;
    }
}

/*
 * One line on top: mode badge, small S-meter, flags, lock, battery. The
 * badge follows the VFO being edited; in dual watch it takes the colour
 * of that side.
 */
static void _ui_drawCompactTop(ui_state_t *ui_state)
{
    const uint16_t h = COMPACT_TOP_H;
    const uint16_t pad = 2;
    const fontSize_t fs = FONT_SIZE_6PT;
    uint16_t base = (uint16_t)(1 + gfx_getFontAscent(fs));
    const channel_t *fch = &last_state.channel;
    const ui_theme_t *th = ui_theme();
    color_t badge_col;
    color_t badge_fg;
    const char *badge;
    uint16_t x = pad;
    uint16_t right = (uint16_t)(CONFIG_SCREEN_WIDTH - pad);
    bool fm_like;

    if (last_state.settings.dual_watch &&
        last_state.dw_focus_b != last_state.dw_side_b)
        fch = &last_state.dw_channel;

    /* Mode badge, in the colour of the mode */
    badge = _ui_modeBadge(fch);
    badge_col = ui_modeColour(fch->mode);
    badge_fg = th->badge_text;
    {
        uint16_t tw = gfx_getTextWidth(fs, badge);

        gfx_drawRect((point_t){ (int16_t)x, 0 }, (uint16_t)(tw + 6), h,
                     badge_col, true);
        gfx_print((point_t){ (int16_t)(x + 3), (int16_t)base }, fs,
                  TEXT_ALIGN_LEFT, badge_fg, "%s", badge);
        x = (uint16_t)(x + tw + 6 + 4);
    }

    /*
     * Dual watch has one receiver: show the side it listens to now,
     * green while that side is receiving.
     */
    if (last_state.settings.dual_watch)
    {
        const char *side = last_state.dw_side_b ? "B" : "A";
        uint16_t sw = (uint16_t)(gfx_getTextWidth(fs, side) + 4);
        bool rx = !platform_getPttStatus() && dual_watch_rx_active();

        x = (uint16_t)(x - 2);
        gfx_drawRect((point_t){ (int16_t)x, 0 }, sw, h,
                     rx ? th->rx : th->fill_dim, true);
        gfx_print((point_t){ (int16_t)(x + 2), (int16_t)base }, fs,
                  TEXT_ALIGN_LEFT, color_white, "%s", side);
        x = (uint16_t)(x + sw + 4);
    }

    /* Battery on the right */
#ifdef CONFIG_BAT_NONE
    {
        char v[8];
        uint16_t vw;

        sniprintf(v, sizeof(v), "%u.%uV", last_state.v_bat / 1000,
                  (last_state.v_bat % 1000) / 100);
        vw = gfx_getTextWidth(fs, v);
        right = (uint16_t)(right - vw);
        gfx_print((point_t){ (int16_t)right, (int16_t)base }, fs,
                  TEXT_ALIGN_LEFT, color_white, "%s", v);
    }
#else
    if (last_state.settings.showBatteryIcon)
    {
        uint16_t bw = 16;
        uint16_t bh = (uint16_t)(h - 3);

        right = (uint16_t)(right - bw);
        gfx_drawBattery((point_t){ (int16_t)right, 2 }, bw, bh,
                        last_state.charge);
    }
    else
    {
        char pct[6];
        uint16_t pw;

        sniprintf(pct, sizeof(pct), "%d%%", last_state.charge);
        pw = gfx_getTextWidth(fs, pct);
        right = (uint16_t)(right - pw);
        gfx_print((point_t){ (int16_t)right, (int16_t)base }, fs,
                  TEXT_ALIGN_LEFT, color_white, "%s", pct);
    }
    right = _ui_drawChargeBolt(right, 2, (uint16_t)(h - 3));
#endif

    /* Keypad lock, left of the battery */
    if (ui_state->input_locked)
    {
        right = (uint16_t)(right - 10);
        gfx_drawSymbol((point_t){ (int16_t)right, (int16_t)base },
                       SYMBOLS_SIZE_6PT, TEXT_ALIGN_LEFT, color_white,
                       SYMBOL_LOCK);
    }

    /* Reverse or mono, then dual watch, left of the lock */
    {
        const char *dir = _ui_dirFlag();

        if (dir != NULL)
        {
            right = (uint16_t)(right - gfx_getTextWidth(fs, dir) - 4);
            gfx_print((point_t){ (int16_t)right, (int16_t)base }, fs,
                      TEXT_ALIGN_LEFT, th->focus, "%s", dir);
        }
        if (_ui_dwFlag())
        {
            right = (uint16_t)(right - DW_ICON_W - 3);
            _ui_drawDwIcon((int16_t)right, 1);
        }
    }

    /* S-meter in what is left between the badge and the icons */
    fm_like = ui_modeHasSquelch(last_state.channel.mode);
    if (right > x + 34)
        _ui_drawMiniSmeter(x, h, last_state.rssi, fm_like,
                           (uint16_t)(right - 2));

    gfx_drawHLine(h, 1, th->divider);
}

void _ui_drawMainTop(ui_state_t * ui_state)
{
    if (_ui_headerCompact())
    {
        _ui_drawCompactTop(ui_state);
        return;
    }
#ifdef CONFIG_RTC
    // Print clock on top bar
    datetime_t local_time = utcToLocalTime(last_state.time,
                                           last_state.settings.utc_timezone);
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "%02d:%02d:%02d", local_time.hour,
              local_time.minute, local_time.second);
#endif
    // If the radio has no built-in battery, print input voltage
#ifdef CONFIG_BAT_NONE
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_RIGHT,
              color_white,"%u.%uV", last_state.v_bat/1000, (last_state.v_bat % 1000) /100);
#else
    if(last_state.settings.showBatteryIcon) {
        // print battery icon on top bar, use 4 px padding
        uint16_t bat_width = CONFIG_SCREEN_WIDTH / 9;
        uint16_t bat_height = layout.top_h - (layout.status_v_pad * 2);
        point_t bat_pos = {CONFIG_SCREEN_WIDTH - bat_width - layout.horizontal_pad,
                        layout.status_v_pad};
        gfx_drawBattery(bat_pos, bat_width, bat_height, last_state.charge);
        _ui_drawChargeBolt((uint16_t)bat_pos.x, layout.status_v_pad,
                           bat_height);
    } else {
        // print the battery percentage
        point_t bat_pos = {layout.top_pos.x, layout.top_pos.y - 2};
        char pct[6];

        sniprintf(pct, sizeof(pct), "%d%%", last_state.charge);
        gfx_print(bat_pos , FONT_SIZE_6PT, TEXT_ALIGN_RIGHT,
        color_white,"%s", pct);
        _ui_drawChargeBolt((uint16_t)(CONFIG_SCREEN_WIDTH -
                                      layout.horizontal_pad -
                                      gfx_getTextWidth(FONT_SIZE_6PT, pct)),
                           layout.status_v_pad,
                           (uint16_t)(layout.top_h - 2 * layout.status_v_pad));
    }
#endif
    point_t icon_pos = layout.top_pos;
    if (ui_state->input_locked == true)
      icon_pos = gfx_drawSymbol(icon_pos, layout.top_symbol_size,
                                TEXT_ALIGN_LEFT, color_white, SYMBOL_LOCK);
#ifdef CONFIG_MESSAGES
    if (messages_countUnread() > 0)
      icon_pos = gfx_drawSymbol(icon_pos, layout.top_symbol_size,
                                TEXT_ALIGN_LEFT, color_white, SYMBOL_MAIL);
#endif
    {
        const char *dir = _ui_dirFlag();

        icon_pos.x = (int16_t)(icon_pos.x + 6);
        if (dir != NULL)
        {
            gfx_print(icon_pos, FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
                      ui_theme()->focus, "%s", dir);
            icon_pos.x = (int16_t)(icon_pos.x + 4 +
                                   gfx_getTextWidth(FONT_SIZE_6PT, dir));
        }
        if (_ui_dwFlag())
            _ui_drawDwIcon(icon_pos.x,
                           (int16_t)(icon_pos.y - DW_ICON_H + 1));
    }
}

void _ui_drawFrequency(void);

void _ui_drawBankChannel()
{
    // Print Bank number, channel number and Channel name
    uint16_t b = (last_state.bank_enabled) ? last_state.bank : 0;
    gfx_print(layout.line1_pos, layout.line1_font, TEXT_ALIGN_CENTER,
              color_white, "%01d-%03d: %.12s",
              b, last_state.channel_index + 1, last_state.channel.name);
}

void _ui_drawChannelLabel()
{
    if (last_state.channel.name[0] != '\0')
    {
        gfx_print(layout.line3_large_pos, layout.line3_large_font,
                  TEXT_ALIGN_CENTER, color_white, "%.12s",
                  last_state.channel.name);
    }
    else
    {
        _ui_drawFrequency();
    }
}

const char* _ui_getToneEnabledString(bool tone_tx_enable, bool tone_rx_enable,
        bool use_abbreviation)
{
    const char *strings[2][4] = {
        {
            currentLanguage->None,
            currentLanguage->Encode,
            currentLanguage->Decode,
            currentLanguage->Both,
        }, {
            "N",
            "T",
            "R",
            "B"
        }
    };


    uint8_t index = (tone_rx_enable << 1) | (tone_tx_enable);
    return strings[use_abbreviation][index];
}

#ifdef CONFIG_M17
/**
 * Module letter carried by a received destination or reflector.
 * ALL and a plain callsign are #All (returns 0).
 */
static char _ui_rxModuleLetter(const char *text)
{
    size_t n;
    char c;

    if (text == NULL)
        return 0;
    while (*text == ' ')
        text++;
    if (text[0] == '\0' || strcmp(text, "ALL") == 0)
        return 0;

    n = strlen(text);
    while (n > 0 && text[n - 1] == ' ')
        n--;
    if (n == 0)
        return 0;

    c = text[n - 1];
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if (c < 'A' || c > 'Z')
        return 0;
    if (n == 1 || text[n - 2] == ' ' || text[n - 2] == '-')
        return c;
    return 0;
}
#endif

void _ui_drawModeInfo(ui_state_t* ui_state)
{
    char bw_str[8] = { 0 };

    switch(last_state.channel.mode)
    {
        case OPMODE_AM:
            gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                      color_white, "%s", currentLanguage->am);
            break;
        case OPMODE_USB:
            gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                      color_white, "%s", currentLanguage->usb);
            break;
        case OPMODE_LSB:
            gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                      color_white, "%s", currentLanguage->lsb);
            break;
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_DPMR:
        case OPMODE_YSF:
        {
            rtxStatus_t st = *rtx_getStatus();
            const char *name = currentLanguage->dstar;

            if (last_state.channel.mode == OPMODE_NXDN)
                name = currentLanguage->nxdn;
            else if (last_state.channel.mode == OPMODE_DPMR)
                name = currentLanguage->dpmr;
            else if (last_state.channel.mode == OPMODE_YSF)
                name = currentLanguage->ysf;
            if (st.dv_synced && st.dv_rx[0] != '\0') {
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", name);
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", st.dv_rx);
            } else {
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", name);
            }
            break;
        }
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
        {
            rtxStatus_t st = *rtx_getStatus();
            const channel_t *pc = &last_state.channel;

            if (st.dv_synced && st.dv_rx[0] != '\0') {
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "P25");
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", st.dv_rx);
            } else if (pc->nxdn_src == 0) {
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "P25 TG%u",
                          (unsigned) pc->dpmr_called);
            } else {
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "P25 NAC%03X TG%u",
                          (unsigned) (pc->nxdn_src & 0xFFFu),
                          (unsigned) pc->dpmr_called);
            }
            break;
        }
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
        {
            rtxStatus_t st = *rtx_getStatus();
            const char *heard = _ui_autoHeard();

#ifdef CONFIG_M17
            /* An M17 call: its caller, as in the M17 mode. */
            if (rtx_autoM17() && st.lsfOk) {
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "Auto M17");
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s",
                          (st.M17_src[0] != '\0') ? st.M17_src : "-");
            } else
#endif
            if (heard != NULL && st.dv_synced && st.dv_rx[0] != '\0') {
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "Auto %s", heard);
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", st.dv_rx);
            } else if (heard != NULL) {
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "Auto %s", heard);
            } else {
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "Auto");
            }
            break;
        }
#endif

        case OPMODE_FM:

            // Get Bandwidth string
            sniprintf(bw_str, 8, "%s",
                      _ui_fmName(last_state.channel.bandwidth));

            // Get encdec string
            const fmInfo_t *fm = &last_state.channel.fm;
            bool tone_tx_enable = fm_tone_type(fm, true) != FM_TONE_OFF;
            bool tone_rx_enable = fm_tone_type(fm, false) != FM_TONE_OFF;
            // Print Bandwidth, Tone and encdec info
            if (tone_tx_enable || tone_rx_enable)
            {
                char tone[8];

                fm_tone_text(tone, sizeof(tone), fm, fm_tone_mainSide(fm));
                gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                          color_white, "%s %s %s", bw_str, tone, _ui_getToneEnabledString(tone_tx_enable, tone_rx_enable, true));
            }
            else
            {
                gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                          color_white, "%s", bw_str );
            }
            break;

        case OPMODE_DMR:
#ifdef CONFIG_DMR
        {
            rtxStatus_t st = *rtx_getStatus();

            /*
             * When a call is heard, dv_rx carries the received TS/CC and
             * talker (OpMode_DMR). Idle: show the channel TX settings.
             */
            if (st.dv_synced && st.dv_rx[0] != '\0') {
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "DMR");
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", st.dv_rx);
            } else {
                uint8_t f;
                uint32_t tg;

                _ui_dmrTxFields(&last_state.channel, &f, &tg);
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white,
                          "DMR TS%u CC%u %s%lu",
                          (((f & 0xA0u) == 0xA0u) ? 1u : 2u),
                          (f & 0x80u) ? (unsigned)(f & 15u) : 1u,
                          ((f & 0x90u) == 0x90u) ? "ID" : "TG",
                          (unsigned long) tg);
            }
            break;
        }
#else
            // Print talkgroup
            gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                    color_white, "DMR TG%s", "");
            break;
#endif

        #ifdef CONFIG_M17
        case OPMODE_M17:
        {
            // Print M17 Destination ID on line 3 of 3
            rtxStatus_t rtxStatus = *rtx_getStatus();

            if(rtxStatus.lsfOk)
            {
                char mod = _ui_rxModuleLetter(rtxStatus.M17_dst);
                const char *call = rtxStatus.M17_src;

                if (mod == 0)
                    mod = _ui_rxModuleLetter(rtxStatus.M17_refl);
                if (call[0] == '\0')
                    call = "-";

                /* Received callsign, CAN and module take the screen. */
                gfx_drawSymbol(layout.line1_pos, layout.line1_symbol_size,
                               TEXT_ALIGN_LEFT, color_white,
                               SYMBOL_CALL_MADE);
                gfx_print(layout.line1_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "%s", call);
                gfx_print(layout.line2_pos, layout.line2_font,
                          TEXT_ALIGN_CENTER, color_white, "CAN %u",
                          (unsigned)rtxStatus.M17_can_rx);
                if (mod != 0)
                    gfx_print(layout.line3_pos, layout.line3_font,
                              TEXT_ALIGN_CENTER, color_white, "%c", mod);
                else
                    gfx_print(layout.line3_pos, layout.line3_font,
                              TEXT_ALIGN_CENTER, color_white, "#All");
            }
            else
            {
                const char *dst = NULL;
                if(ui_state->edit_mode)
                {
                    dst = ui_state->new_callsign;
                }
                else
                {
                    if(strnlen(rtxStatus.destination_address, 10) == 0)
                        dst = currentLanguage->broadcast;
                    else
                        dst = rtxStatus.destination_address;
                }

                gfx_print(layout.line2_pos, layout.line2_font, TEXT_ALIGN_CENTER,
                          color_white, "M17 #%s", dst);
            }
            break;
        }
        #endif

        #ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            (void) ui_state;
            _ui_drawTetraInfo();
            break;
        #endif
    }
}

static void _ui_drawMhzCentered(uint16_t y_baseline, fontSize_t freq_font,
                                freq_t freq);

void _ui_drawFrequency()
{
    freq_t freq = platform_getPttStatus() ? last_state.channel.tx_frequency
                                          : last_state.channel.rx_frequency;

    _ui_drawMhzCentered(layout.line3_large_pos.y, layout.line3_large_font,
                        freq);
}

static uint8_t _ui_input_int_digits(void)
{
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
    return (uint8_t)(freq_entry_digits(last_state.settings.extendedRx) - 4);
#else
    return 3;
#endif
}

void _ui_drawVFOMiddleInput(ui_state_t* ui_state)
{
    uint8_t whole = _ui_input_int_digits();
    uint8_t insert_pos = (uint8_t)(ui_state->input_position + 3);
    char input_char = (char)(ui_state->input_number + '0');
    const char *rx_blank = (whole >= 4) ? ">Rx:____.____" : ">Rx:___.____";
    const char *tx_blank = (whole >= 4) ? ">Tx:____.____" : ">Tx:___.____";
    const char *rx_fmt = (whole >= 4) ? ">Rx:%04lu.%04lu" : ">Rx:%03lu.%04lu";
    const char *tx_fmt = (whole >= 4) ? ">Tx:%04lu.%04lu" : ">Tx:%03lu.%04lu";
    const char *rx_show = (whole >= 4) ? " Rx:%04lu.%04lu" : " Rx:%03lu.%04lu";
    const char *tx_show = (whole >= 4) ? " Tx:%04lu.%04lu" : " Tx:%03lu.%04lu";

    if (ui_state->input_position > whole)
        insert_pos = (uint8_t)(insert_pos + 1);

    if(ui_state->input_set == SET_RX)
    {
        if(ui_state->input_position == 0)
        {
            gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                      color_white, rx_fmt,
                      (unsigned long)ui_state->new_rx_frequency / 1000000,
                      (unsigned long)(ui_state->new_rx_frequency % 1000000)
                          / 100);
        } else {
            if(ui_state->input_position == 1)
                strcpy(ui_state->new_rx_freq_buf, rx_blank);
            ui_state->new_rx_freq_buf[insert_pos] = input_char;
            gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                      color_white, ui_state->new_rx_freq_buf);
        }
        /* The TX frequency of the side being edited (dual watch). */
        const channel_t *fch = &last_state.channel;

        if (last_state.settings.dual_watch &&
            last_state.dw_focus_b != last_state.dw_side_b)
            fch = &last_state.dw_channel;
        gfx_print(layout.line3_large_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, tx_show,
                  (unsigned long)fch->tx_frequency / 1000000,
                  (unsigned long)(fch->tx_frequency % 1000000) / 100);
    }
    else if(ui_state->input_set == SET_TX)
    {
        gfx_print(layout.line2_pos, layout.input_font, TEXT_ALIGN_CENTER,
                  color_white, rx_show,
                  (unsigned long)ui_state->new_rx_frequency / 1000000,
                  (unsigned long)(ui_state->new_rx_frequency % 1000000) / 100);
        if(ui_state->input_position == 0)
        {
            gfx_print(layout.line3_large_pos, layout.input_font,
                      TEXT_ALIGN_CENTER, color_white, tx_fmt,
                      (unsigned long)ui_state->new_rx_frequency / 1000000,
                      (unsigned long)(ui_state->new_rx_frequency % 1000000)
                          / 100);
        }
        else
        {
            if(ui_state->input_position == 1)
                strcpy(ui_state->new_tx_freq_buf, tx_blank);
            ui_state->new_tx_freq_buf[insert_pos] = input_char;
            gfx_print(layout.line3_large_pos, layout.input_font,
                      TEXT_ALIGN_CENTER, color_white,
                      ui_state->new_tx_freq_buf);
        }
    }
}

void _ui_drawMainBottom()
{
    // Squelch bar
    rssi_t   rssi = last_state.rssi;
    /* No squelch bar for the digital modes: they have no squelch. */
    uint8_t  squelch = ui_modeHasSquelch(last_state.channel.mode)
                     ? last_state.settings.sqlLevel : 0;
    uint8_t  volume = last_state.volume;
    uint16_t meter_width = CONFIG_SCREEN_WIDTH - 2 * layout.horizontal_pad;
    uint16_t meter_height = layout.bottom_h;
    point_t meter_pos = { layout.horizontal_pad,
                          CONFIG_SCREEN_HEIGHT - meter_height - layout.bottom_pad};
    uint8_t mic_level = platform_getMicLevel();
    switch(last_state.channel.mode)
    {
        case OPMODE_AM:
        case OPMODE_USB:
        case OPMODE_LSB:
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
        case OPMODE_DSTAR:
        case OPMODE_NXDN:
        case OPMODE_DPMR:
        case OPMODE_YSF:
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
#endif
        case OPMODE_FM:
            gfx_drawSmeter(meter_pos,
                           meter_width,
                           meter_height,
                           rssi,
                           squelch,
                           volume,
                           true,
                           yellow_fab413);
            break;
        case OPMODE_DMR:
            gfx_drawSmeterLevel(meter_pos,
                                meter_width,
                                meter_height,
                                rssi,
                                mic_level,
                                volume,
                                true);
            break;
        #ifdef CONFIG_M17
        case OPMODE_M17:
            gfx_drawSmeterLevel(meter_pos,
                                meter_width,
                                meter_height,
                                rssi,
                                mic_level,
                                volume,
                                true);
            break;
        #endif
        #ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            gfx_drawSmeterLevel(meter_pos,
                                meter_width,
                                meter_height,
                                rssi,
                                mic_level,
                                volume,
                                true);
            break;
        #endif
    }
}

static void _ui_truncateToWidth(char *dst, size_t dst_len, fontSize_t fs,
                                const char *src, uint16_t max_w);

/**
 * Mockup-style chip: size to text, baseline vertically inside the box.
 * Text is cut so it cannot wrap onto the next screen line.
 * @return width of the drawn chip (for layout chaining).
 */
static uint16_t _ui_drawChipFg(uint16_t x, uint16_t y, color_t bg,
                               color_t fg, const char *text)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    const uint16_t pad_x = 5;
    const uint16_t pad_y = 2;
    char shown[24];
    uint16_t room = 0;
    uint16_t tw;
    uint8_t fh;
    uint16_t w;
    uint16_t h;

    if (CONFIG_SCREEN_WIDTH > (uint16_t)(x + 2 * pad_x))
        room = (uint16_t)(CONFIG_SCREEN_WIDTH - x - 2 * pad_x);
    _ui_truncateToWidth(shown, sizeof(shown), fs, text, room);
    tw = gfx_getTextWidth(fs, shown);
    fh = gfx_getFontHeight(fs);
    w = tw + (uint16_t)(2 * pad_x);
    h = (uint16_t)fh + (uint16_t)(2 * pad_y);

    if (h < 12)
        h = 12;

    gfx_drawRect((point_t){ x, y }, w, h, bg, true);
    /*
     * TEXT_ALIGN_CENTER ignores start.x and centers on the whole
     * screen — use LEFT with an explicit inset so the label sits
     * inside the chip.
     */
    point_t tp = { (uint16_t)(x + pad_x),
                   (uint16_t)(y + pad_y + fh) };
    gfx_print(tp, fs, TEXT_ALIGN_LEFT, fg, "%s", shown);
    return w;
}

static uint16_t _ui_drawChip(uint16_t x, uint16_t y, color_t bg,
                             const char *text)
{
    return _ui_drawChipFg(x, y, bg, color_white, text);
}

/* Mode chip: the mode colour with the Modern style. */
static uint16_t _ui_drawModeChip(uint16_t x, uint16_t y, uint8_t mode,
                                 const char *text)
{
    const ui_theme_t *th = ui_theme();

    return _ui_drawChipFg(x, y, ui_modeColour(mode), th->badge_text, text);
}

/**
 * Short mode line. FM adds its tone ("FM CT T 79.1", "FM DCS B 023N"),
 * M17 adds this
 * channel's CAN and its own module ("M17 CAN 0 B").
 */
#if defined(CONFIG_DMR) && defined(CONFIG_DMR_RX)
/**
 * The DMR flags and talkgroup a channel transmits with: those of the call
 * answered while a PTT answers one on its frequency (Reply hold), else
 * the channel's.
 */
static void _ui_dmrTxFields(const channel_t *ch, uint8_t *flags,
                            uint32_t *tg)
{
    uint8_t f;
    uint32_t t, hz;

    *flags = ch->nxdn_96;
    *tg = ch->dpmr_called;
    /* Not the whole status: this runs deep in the UI's stack */
    if (dmrStatus_getAnswer(&f, &t, &hz) && hz == ch->rx_frequency) {
        *flags = f;
        *tg = t;
    }
}
#elif defined(CONFIG_DMR)
static void _ui_dmrTxFields(const channel_t *ch, uint8_t *flags,
                            uint32_t *tg)
{
    *flags = ch->nxdn_96;
    *tg = ch->dpmr_called;
}
#endif

static void _ui_formatMode(char *buf, size_t len, const channel_t *ch)
{
    switch (ch->mode)
    {
        case OPMODE_AM:
            sniprintf(buf, len, "%s", currentLanguage->am);
            break;
        case OPMODE_USB:
            sniprintf(buf, len, "%s", currentLanguage->usb);
            break;
        case OPMODE_LSB:
            sniprintf(buf, len, "%s", currentLanguage->lsb);
            break;
        case OPMODE_FM:
        {
            bool tx = fm_tone_type(&ch->fm, true) != FM_TONE_OFF;
            bool rx = fm_tone_type(&ch->fm, false) != FM_TONE_OFF;
            const char *name = _ui_fmName(ch->bandwidth);

            if (tx || rx)
            {
                char tone[8];

                fm_tone_text(tone, sizeof(tone), &ch->fm, tx);
                sniprintf(buf, len, "%s %s %s %s", name,
                          fm_tone_type(&ch->fm, tx) >= FM_TONE_DCS_N
                              ? "DCS" : "CT",
                          _ui_getToneEnabledString(tx, rx, true), tone);
            }
            else
            {
                sniprintf(buf, len, "%s", name);
            }
            break;
        }
#ifdef CONFIG_M17
        case OPMODE_M17:
        {
            char mod = channel_m17_module(ch);
            unsigned can = (unsigned)ch->m17.txCan;

            if (mod != 0)
                sniprintf(buf, len, "M17 CAN %u %c", can, mod);
            else
                sniprintf(buf, len, "M17 CAN %u #All", can);
            break;
        }
#endif
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            sniprintf(buf, len, "T");
            break;
#endif
#ifdef CONFIG_DSTAR
        case OPMODE_DSTAR:
            sniprintf(buf, len, "%s", currentLanguage->dstar);
            break;
#endif
#ifdef CONFIG_NXDN
        case OPMODE_NXDN:
            sniprintf(buf, len, "%s %s R%u", currentLanguage->nxdn,
                      (ch->nxdn_96 & 0x40u) ? "12.5" : "6.25",
                      ch->nxdn_ran);
            break;
#endif
#ifdef CONFIG_YSF
        case OPMODE_YSF:
            sniprintf(buf, len, "%s %s T%u R%u",
                      currentLanguage->ysf,
                      ch->ysf_narrow ? "N" : "W",
                      (unsigned) ch->ysf_tx_dgid,
                      (unsigned) ch->ysf_rx_dgid);
            break;
#endif
#ifdef CONFIG_DPMR
        case OPMODE_DPMR:
            sniprintf(buf, len, "%s", currentLanguage->dpmr);
            break;
#endif
#ifdef CONFIG_DMR
        case OPMODE_DMR:
        {
            uint8_t f;
            uint32_t tg;

            _ui_dmrTxFields(ch, &f, &tg);
            sniprintf(buf, len, "DMR TS%u CC%u %s%lu",
                      (((f & 0xA0u) == 0xA0u) ? 1u : 2u),
                      (f & 0x80u) ? (unsigned) (f & 15u) : 1u,
                      ((f & 0x90u) == 0x90u) ? "ID" : "TG",
                      (unsigned long) tg);
            break;
        }
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            if (ch->nxdn_src == 0)
                sniprintf(buf, len, "P25 TG%u", (unsigned) ch->dpmr_called);
            else
                sniprintf(buf, len, "P25 NAC%03X TG%u",
                          (unsigned) (ch->nxdn_src & 0xFFFu),
                          (unsigned) ch->dpmr_called);
            break;
#endif
#ifdef CONFIG_DVAUTO
        case OPMODE_AUTO:
        {
            const char *heard = _ui_autoHeard();

            if (heard != NULL)
                sniprintf(buf, len, "Auto %s", heard);
            else
                sniprintf(buf, len, "Auto");
            break;
        }
#endif
        default:
            sniprintf(buf, len, "---");
            break;
    }
}

/**
 * Mode line. While the M17 module is being typed, show that buffer
 * (it starts with '_') instead of the saved destination.
 */
static void _ui_modeTag(char *buf, size_t len, const channel_t *ch,
                        bool editing, const ui_state_t *ui)
{
#ifdef CONFIG_M17
    if (editing && ui != NULL && ui->edit_mode &&
        ch->mode == OPMODE_M17)
    {
        sniprintf(buf, len, "M17 %s", ui->new_callsign);
        return;
    }
#endif
    _ui_formatMode(buf, len, ch);
}

#ifdef CONFIG_TETRA
/**
 * Cell identity while this VFO is the live receiver, or scan wait.
 * @param active_rx: true when the demodulator is on this VFO.
 */
static void _ui_tetraNetText(char *buf, size_t len, bool active_rx)
{
    struct tetraStatus ts;

    buf[0] = '\0';
    /*
     * The other VFO keeps its own channel text. Network data is drawn
     * only for the receiver that is actually on this frequency.
     */
    if (!active_rx)
        return;

    tetra_getStatus(&ts);
    if (!ts.sync)
        return;
    if (ts.sysinfo)
        sniprintf(buf, len, "%u-%u LA %u", ts.mcc, ts.mnc, ts.la);
    else
        sniprintf(buf, len, "%u-%u CC %u", ts.mcc, ts.mnc, ts.colourCode);
}
#endif

static fontSize_t _ui_fracFont(fontSize_t main)
{
    if (main >= FONT_SIZE_10PT)
        return FONT_SIZE_6PT;
    if (main > FONT_SIZE_5PT)
        return FONT_SIZE_5PT;
    return main;
}

/**
 * Three digits after the decimal. Steps finer than 5 kHz can land
 * on a further digit (12.5 kHz → "5", 6.25 kHz → "25", 8.33 kHz →
 * "33"), drawn small.
 */
static void _ui_mhzParts(freq_t freq, char *body, size_t blen,
                         char *extra, size_t elen)
{
    unsigned long mhz = (unsigned long)(freq / 1000000lu);
    unsigned long frac = (unsigned long)((freq % 1000000lu) / 1000);
    uint32_t rem = (uint32_t)(freq % 1000lu);
    uint32_t step = 0;

    sniprintf(body, blen, "%lu.%03lu", mhz, frac);
    if (elen > 0)
        extra[0] = '\0';
    if (last_state.step_index < n_freq_steps)
        step = freq_steps[last_state.step_index];
    if (step == 0 || (step % 5000u) == 0 || rem == 0)
        return;
    if ((rem % 100u) == 0)
        sniprintf(extra, elen, "%lu", (unsigned long)(rem / 100u));
    else
    {
        /* 8.33 kHz: 333 and 667 Hz are shown "33" and "67" */
        uint32_t tens = (rem + 5u) / 10u;

        sniprintf(extra, elen, "%02lu",
                  (unsigned long)((tens > 99u) ? 99u : tens));
    }
}

/**
 * Large frequency, optional small step digit, then "MHz".
 */
static void _ui_drawMhzCentered(uint16_t y_baseline, fontSize_t freq_font,
                                freq_t freq)
{
    char body[16] = { 0 };
    char extra[4] = { 0 };
    const char *unit = " MHz";
    fontSize_t unit_font = (freq_font > FONT_SIZE_6PT) ? FONT_SIZE_6PT
                                                       : freq_font;
    fontSize_t frac_font = _ui_fracFont(freq_font);
    uint16_t x;

    _ui_mhzParts(freq, body, sizeof(body), extra, sizeof(extra));

    /*
     * 1000 MHz needs one more digit. Drop one font size when the
     * line would run past the screen edge.
     */
    if (freq >= 1000000000u && freq_font > FONT_SIZE_6PT) {
        uint16_t wide = (uint16_t)(gfx_getTextWidth(freq_font, body)
                                   + gfx_getTextWidth(unit_font, unit));

        if (extra[0] != '\0')
            wide = (uint16_t)(wide + gfx_getTextWidth(frac_font, extra));
        if (wide > CONFIG_SCREEN_WIDTH) {
            freq_font = (fontSize_t)(freq_font - 1);
            unit_font = (freq_font > FONT_SIZE_6PT) ? FONT_SIZE_6PT : freq_font;
            frac_font = _ui_fracFont(freq_font);
        }
    }

    uint16_t bw = gfx_getTextWidth(freq_font, body);
    uint16_t ew = extra[0] ? gfx_getTextWidth(frac_font, extra) : 0;
    uint16_t uw = gfx_getTextWidth(unit_font, unit);
    uint16_t total = (uint16_t)(bw + ew + uw);
    uint16_t x0 = (CONFIG_SCREEN_WIDTH > total)
                      ? (uint16_t)((CONFIG_SCREEN_WIDTH - total) / 2)
                      : 0;

    gfx_print((point_t){ x0, y_baseline }, freq_font, TEXT_ALIGN_LEFT,
              color_white, "%s", body);
    x = (uint16_t)(x0 + bw);
    if (extra[0] != '\0')
    {
        gfx_print((point_t){ x, y_baseline }, frac_font, TEXT_ALIGN_LEFT,
                  color_white, "%s", extra);
        x = (uint16_t)(x + ew);
    }
    gfx_print((point_t){ x, y_baseline }, unit_font, TEXT_ALIGN_LEFT,
              color_white, "%s", unit);
}

static const fontSize_t _ui_font_ladder[] = {
    FONT_SIZE_16PT,
    FONT_SIZE_12PT,
    FONT_SIZE_10PT,
    FONT_SIZE_8PT,
    FONT_SIZE_6PT,
    FONT_SIZE_5PT
};

enum
{
    INFO_TITLE = 0,
    INFO_FREQ,
    INFO_NUM
};

/**
 * Largest font for each line that still fits the band.
 * Line 0 (label) grows first, then frequency, then channel number.
 */
static void _ui_fitInfoFonts(fontSize_t *fs, int n, uint16_t avail,
                             const char *text[], const bool is_freq[],
                             freq_t freq, fontSize_t max_fs)
{
    const uint16_t gap = 1;
    const int nfonts = (int)(sizeof(_ui_font_ladder) /
                             sizeof(_ui_font_ladder[0]));
    const uint16_t max_w = (CONFIG_SCREEN_WIDTH > 8)
                               ? (uint16_t)(CONFIG_SCREEN_WIDTH - 8)
                               : CONFIG_SCREEN_WIDTH;
    char body[16];

    for (int i = 0; i < n; i++)
        fs[i] = FONT_SIZE_5PT;

    for (int pri = 0; pri < n; pri++)
    {
        for (int fi = 0; fi < nfonts; fi++)
        {
            fontSize_t try_fs = _ui_font_ladder[fi];
            fontSize_t saved = fs[pri];
            uint16_t sum = 0;
            uint16_t tw;
            fontSize_t unit_fs;

            if (try_fs > max_fs)
                continue;

            fs[pri] = try_fs;
            for (int i = 0; i < n; i++)
                sum = (uint16_t)(sum + gfx_getFontAscent(fs[i]) +
                                 gfx_getFontDescent(fs[i]));
            if (n > 1)
                sum = (uint16_t)(sum + gap * (uint16_t)(n - 1));

            if (is_freq[pri])
            {
                char extra[4];

                _ui_mhzParts(freq, body, sizeof(body), extra, sizeof(extra));
                unit_fs = (try_fs > FONT_SIZE_6PT) ? FONT_SIZE_6PT : try_fs;
                tw = (uint16_t)(gfx_getTextWidth(try_fs, body) +
                                gfx_getTextWidth(unit_fs, " MHz"));
                if (extra[0] != '\0')
                    tw = (uint16_t)(tw + gfx_getTextWidth(_ui_fracFont(try_fs),
                                                         extra));
            }
            else
            {
                tw = gfx_getTextWidth(try_fs, text[pri]);
            }

            if (sum > avail || tw > max_w)
                fs[pri] = saved;
            else
                break;
        }
    }
}

/**
 * Keep the longest prefix of src that fits in max_w pixels.
 */
static void _ui_truncateToWidth(char *dst, size_t dst_len, fontSize_t fs,
                                const char *src, uint16_t max_w)
{
    size_t n = 0;
    uint16_t width = 0;

    if (dst_len == 0)
        return;
    dst[0] = '\0';
    if (src == NULL || max_w == 0)
        return;

    /*
     * Glyphs are measured one by one: gfx_getTextWidth stops at the screen
     * edge, so the width of the whole text would hide the glyph that
     * crosses it. A character without a glyph takes no room and does not
     * end the text.
     */
    while (src[n] != '\0' && n + 1 < dst_len)
    {
        const char one[2] = { src[n], '\0' };
        uint16_t w = gfx_getTextWidth(fs, one);

        if (width + w > max_w)
            break;
        width += w;
        dst[n] = src[n];
        n++;
    }
    dst[n] = '\0';
}

/**
 * Label alone, centered, cut to the screen width.
 * The channel number is drawn in the side slot, not here.
 */
/*
 * A label too long even in the smallest font scrolls: one character
 * every LABEL_STEP_MS, with a pause at each end.
 */
#define LABEL_STEP_MS  350
#define LABEL_PAUSE    4
#define LABEL_MIN_FONT FONT_SIZE_8PT

static long long label_scroll_until;
static long long label_scroll_step = -1;

/* True when a scrolling label has moved since it was drawn. */
bool _ui_labelScrollDue(void)
{
    long long now = getTick();

    return now < label_scroll_until &&
           now / LABEL_STEP_MS != label_scroll_step;
}

static void _ui_drawTitleLine(uint16_t baseline, fontSize_t label_fs,
                              const char *label)
{
    char shown[CPS_STR_SIZE];
    const uint16_t margin = 4;
    uint16_t max_w = (CONFIG_SCREEN_WIDTH > margin * 2)
                         ? (uint16_t)(CONFIG_SCREEN_WIDTH - margin * 2)
                         : CONFIG_SCREEN_WIDTH;
    uint16_t lw;
    uint16_t x;
    size_t len;

    if (label == NULL || label[0] == '\0')
        return;

    /* Smaller fonts first, down to LABEL_MIN_FONT, for a long label. */
    len = strlen(label);
    _ui_truncateToWidth(shown, sizeof(shown), label_fs, label, max_w);
    while (strlen(shown) < len && label_fs > LABEL_MIN_FONT)
    {
        label_fs = (fontSize_t) (label_fs - 1);
        _ui_truncateToWidth(shown, sizeof(shown), label_fs, label, max_w);
    }
    if (strlen(shown) < len)
    {
        long long step = getTick() / LABEL_STEP_MS;
        size_t last = 0;
        long long pos;

        /* First start from which the rest of the label fits. */
        while (last < len)
        {
            _ui_truncateToWidth(shown, sizeof(shown), label_fs,
                                label + last, max_w);
            if (strlen(shown) == len - last)
                break;
            last++;
        }
        pos = step % (long long) (last + 1 + 2 * LABEL_PAUSE) - LABEL_PAUSE;
        if (pos < 0)
            pos = 0;
        if (pos > (long long) last)
            pos = (long long) last;
        _ui_truncateToWidth(shown, sizeof(shown), label_fs,
                            label + pos, max_w);
        label_scroll_step = step;
        label_scroll_until = getTick() + 2 * LABEL_STEP_MS;
        gfx_print((point_t){ margin, baseline }, label_fs, TEXT_ALIGN_LEFT,
                  color_white, "%s", shown);
        return;
    }
    lw = gfx_getTextWidth(label_fs, shown);
    x = (CONFIG_SCREEN_WIDTH > lw)
            ? (uint16_t)((CONFIG_SCREEN_WIDTH - lw) / 2) : margin;
    gfx_print((point_t){ x, baseline }, label_fs, TEXT_ALIGN_LEFT,
              color_white, "%s", shown);
}

/**
 * Side slot: channel number on a memory, "VFO A/B" on a VFO.
 * dw_side_b tracks which stored VFO is currently in state.channel.
 */
/*
 * Sweeping or confirming on this panel: only "Scanning" is drawn in the
 * channel area. Numbers, modes and CSS change too fast to read.
 */
static bool _ui_scanQuiet(bool scanned)
{
    scanView_t v;

    if (!scanned || !scan_is_on())
        return false;
    scan_view(&v);
    return v.phase == SCAN_SWEEP || v.phase == SCAN_CONFIRM;
}

/*
 * Channel number of a memory index, from 1. A VFO that uses a bank holds
 * a rank in it. dw: the index is that of last_state.dw_channel.
 */
static unsigned _ui_memNumber(bool dw, uint16_t index)
{
    bool in_bank = dw ? last_state.dw_bank_enabled : last_state.bank_enabled;

    if (in_bank)
    {
        int ch = mem_bankChannel(dw ? last_state.dw_bank : last_state.bank,
                                 index);

        if (ch >= 0)
            index = (uint16_t)ch;
    }
    return (unsigned)index + 1u;
}

/* " Bk3": the VFO uses bank 3, by its row in Menu > Banks; else "". */
#define BANK_TAG_LEN 6
static void _ui_bankTag(char *buf, size_t len, bool dw)
{
    bool in_bank = dw ? last_state.dw_bank_enabled : last_state.bank_enabled;

    buf[0] = '\0';
    if (in_bank)
        sniprintf(buf, len, " Bk%u",
                  (unsigned)(dw ? last_state.dw_bank : last_state.bank) + 1u);
}

/* Room for "512 Bk32 R" */
#define SIDE_MARK_LEN 12
static void _ui_sideMark(char *buf, size_t len, bool mem, uint16_t index,
                          int side)
{
    if (mem)
    {
        bool dw = side >= 0 && (side == 1) != last_state.dw_side_b;
        char bank[BANK_TAG_LEN];

        _ui_bankTag(bank, sizeof(bank), dw);
        /* R: the channel roams over its bank (core/roam.h). */
        sniprintf(buf, len, "%u%s%s", _ui_memNumber(dw, index), bank,
                  (side < 0 ? roam_is_on() : roam_side_is_on(side == 1))
                      ? " R" : "");
    }
    else if (side == 1 || (side < 0 && last_state.dw_side_b))
        sniprintf(buf, len, "VFO B");
    else
        sniprintf(buf, len, "VFO A");
}

/**
 * Stack the name line and the frequency in a band, largest first.
 *
 * A VFO is frequency only. On a memory channel the label is its own
 * line and is cut if it is wider than the screen. The channel number
 * is not drawn here.
 * ch_display:
 *   FREQ           — frequency only
 *   LABEL          — label
 *   LABEL_FREQ     — label, then frequency
 *   NUM            — channel number only
 *   LABEL_NUM      — label, then number
 *   LABEL_FREQ_NUM — label, frequency, then number
 */
/*
 * While a scan sweeps, the scanned panel shows "Scanning" with one to
 * three dots instead of the frequencies or labels going by, so the
 * scan reads as alive. A VFO scan briefly shows the frequency reached
 * at each new MHz, at the start, and when it wraps to the other end,
 * unless the range is narrower than 1 MHz (PMR446 and the like).
 * The dots and the frequency follow the clock, not the scan steps.
 */
#define SCAN_DOT_MS   350
#define SCAN_FLASH_MS 500

static bool      info_scan;           /* panel drawn is the scanned one */
static bool      info_label_only;     /* the frequency is on another line */
static bool      scan_prev_valid;
static uint16_t  scan_prev_pos;
static bool      scan_prev_down;
static freq_t    scan_track_lo;       /* range identity for band changes */
static uint16_t  scan_track_total;
static uint32_t  scan_flash_mhz;      /* MHz last shown */
static freq_t    scan_flash_freq;
static long long scan_flash_until;
static long long scan_dot_drawn = -1;
static bool      scan_flash_drawn;
static uint8_t   scan_track_plan;

/*
 * The first step of a new MHz in the sweep direction: the one that was
 * probed when the MHz changed. The screen samples the sweep less often
 * than it steps, so v.freq is often a few steps past it (155.0125 or
 * 160.025 shown for 155.000 and 160.000 probed).
 */
static freq_t _ui_scanMhzStep(const scanView_t *v, uint32_t mhz)
{
    uint64_t edge;
    uint32_t span;
    uint32_t n;

    if (v->step == 0 || v->freq < v->lo)
        return v->freq;
    if (!v->down)
    {
        edge = (uint64_t)mhz * 1000000u;
        if (edge <= v->lo)
            return v->lo;
        span = (uint32_t)(edge - v->lo);
        n = freq_step_fit(v->step, span);
        if (freq_step_span(v->step, (int32_t)n) < (int64_t)span)
            n++;
        return (freq_t)(v->lo + freq_step_span(v->step, (int32_t)n));
    }
    edge = (uint64_t)(mhz + 1u) * 1000000u - 1u;
    if (edge < v->lo)
        return v->freq;
    n = freq_step_fit(v->step, (uint32_t)(edge - v->lo));
    return (freq_t)(v->lo + freq_step_span(v->step, (int32_t)n));
}

static void _ui_scanFlash(freq_t f, long long now)
{
    scan_flash_freq = f;
    scan_flash_until = now + SCAN_FLASH_MS;
}

/*
 * What the scanned panel shows. @return false to draw the channel as
 * usual (no scan, or holding on a signal), else true with *flash set
 * when *f is to be shown, or "Scanning" and its dots in txt.
 */
static bool _ui_scanShown(bool *flash, freq_t *f, char *txt, size_t len)
{
    long long now = getTick();
    scanView_t v;
    unsigned dots;

    if (!scan_is_on())
    {
        scan_prev_valid = false;
        return false;
    }
    scan_view(&v);
    /* Holding: the channel as usual; going on shows no frequency. */
    if (v.phase != SCAN_SWEEP && v.phase != SCAN_CONFIRM)
        return false;

    /*
     * Follow the sweep only: a candidate being confirmed, or the sweep
     * going on after it, may sit behind the furthest entry probed.
     * A new range (P1/P2) resets the MHz tracking so the first pass
     * still flashes each MHz. Narrow ranges skip start and wrap flashes.
     */
    /*
     * A VFO in a channel plan (Marine, PMR446, CB) scans its channels:
     * "Scanning" only, with the progress bar; no channel number nor
     * frequency goes by.
     */
    if (v.plan != CHPLAN_OFF && v.freq != 0 && v.phase == SCAN_SWEEP)
    {
        scan_flash_until = 0;
        scan_track_plan = v.plan;
        scan_track_lo = 0;
        scan_track_total = v.total;
        scan_prev_valid = true;
        scan_prev_pos = v.pos;
        scan_prev_down = v.down;
    }
    else if (!v.mem && v.freq != 0 && v.phase == SCAN_SWEEP)
    {
        uint32_t mhz = (uint32_t)(v.freq / 1000000u);
        uint16_t jump = (v.pos > scan_prev_pos)
                            ? (uint16_t)(v.pos - scan_prev_pos)
                            : (uint16_t)(scan_prev_pos - v.pos);
        bool range_new = !scan_prev_valid || v.lo != scan_track_lo ||
                         scan_track_plan != CHPLAN_OFF ||
                         v.total != scan_track_total ||
                         v.down != scan_prev_down;
        bool narrow = v.step != 0 && v.total > 1 &&
                      ((uint64_t)(v.total - 1) * (uint64_t)v.step <
                       1000000ull);
        /* Half the list in one go: back to the other end. */
        bool wrap = scan_prev_valid && !range_new && v.total > 2 &&
                    jump > v.total / 2;
        bool further = v.down ? (mhz < scan_flash_mhz)
                              : (mhz > scan_flash_mhz);

        if (range_new)
        {
            if (!narrow)
                _ui_scanFlash(v.freq, now);
            scan_flash_mhz = mhz;
            scan_track_lo = v.lo;
            scan_track_total = v.total;
            scan_track_plan = CHPLAN_OFF;
        }
        else if (wrap)
        {
            if (!narrow)
                _ui_scanFlash(v.freq, now);
            scan_flash_mhz = mhz;
        }
        else if (further)
        {
            _ui_scanFlash(_ui_scanMhzStep(&v, mhz), now);
            scan_flash_mhz = mhz;
        }
        scan_prev_valid = true;
        scan_prev_pos = v.pos;
        scan_prev_down = v.down;
    }

    scan_dot_drawn = now / SCAN_DOT_MS;
    scan_flash_drawn = now < scan_flash_until;
    *flash = scan_flash_drawn && !v.mem;
    *f = scan_flash_freq;
    dots = (unsigned)(scan_dot_drawn % 4);
    /* A plan: "Scanning" only, never a frequency */
    if (v.plan != CHPLAN_OFF)
        *flash = false;
    sniprintf(txt, len, "Scanning%.*s", (int)dots, "...");
    return true;
}

/* A new dot, or the end of a frequency shown: the screen must redraw. */
bool _ui_scanAnimDue(void)
{
    long long now = getTick();
    scanView_t v;

    if (!scan_is_on() || scan_dot_drawn < 0)
        return false;
    scan_view(&v);
    if (v.phase != SCAN_SWEEP && v.phase != SCAN_CONFIRM)
        return false;
    return now / SCAN_DOT_MS != scan_dot_drawn ||
           (now < scan_flash_until) != scan_flash_drawn;
}

/* "Scanning" and its dots, the word kept in place as the dots change. */
static void _ui_drawScanning(uint16_t y, uint16_t h, const char *txt)
{
    const char *full = "Scanning...";
    const char *text[1] = { full };
    bool is_freq[1] = { false };
    fontSize_t fs[1];
    uint16_t w;
    uint16_t x;
    uint8_t asc;
    uint8_t desc;
    uint16_t base;

    _ui_fitInfoFonts(fs, 1, h, text, is_freq, 0, FONT_SIZE_12PT);
    w = gfx_getTextWidth(fs[0], full);
    x = (CONFIG_SCREEN_WIDTH > w) ? (uint16_t)((CONFIG_SCREEN_WIDTH - w) / 2)
                                  : 0;
    asc = gfx_getFontAscent(fs[0]);
    desc = gfx_getFontDescent(fs[0]);
    base = (uint16_t)(y + asc);
    if (h > asc + desc)
        base = (uint16_t)(y + (h - asc - desc) / 2 + asc);
    gfx_print((point_t){ (int16_t)x, (int16_t)base }, fs[0], TEXT_ALIGN_LEFT,
              ui_theme()->focus, "%s", txt);
}

static void _ui_drawChannelInfo(uint16_t y, uint16_t h, const channel_t *ch,
                                bool mem, uint16_t index, bool ptt)
{
    ch_display_t disp = last_state.settings.ch_display;
    bool want_title = false;
    bool want_freq = false;
    bool want_num = false;
    int kind[3];
    const char *text[3];
    bool is_freq[3];
    fontSize_t fs[3];
    char label[CPS_STR_SIZE];
    char num[8];
    char plab[16];
    int n = 0;
    freq_t freq = ptt ? ch->tx_frequency : ch->rx_frequency;
    const uint16_t gap = 1;

    if (mem && info_label_only && ch->name[0] != '\0')
        disp = CH_DISPLAY_LABEL;
    if (mem)
    {
        want_title = (disp == CH_DISPLAY_LABEL ||
                      disp == CH_DISPLAY_LABEL_FREQ ||
                      disp == CH_DISPLAY_LABEL_NUM ||
                      disp == CH_DISPLAY_LABEL_FREQ_NUM) &&
                     ch->name[0] != '\0';
        want_freq = disp == CH_DISPLAY_FREQ ||
                    disp == CH_DISPLAY_LABEL_FREQ ||
                    disp == CH_DISPLAY_LABEL_FREQ_NUM;
        want_num = disp == CH_DISPLAY_NUM ||
                   disp == CH_DISPLAY_LABEL_NUM ||
                   disp == CH_DISPLAY_LABEL_FREQ_NUM;
    }
    else
        want_freq = true;

    /* A VFO in a channel plan: its channel above the frequency */
    plab[0] = '\0';
    if (!mem && ui_planLabel(ch, plab, sizeof(plab)))
        want_title = true;

    if (info_scan && !ptt && h >= 8)
    {
        char txt[16];
        bool flash;
        freq_t ff;

        if (_ui_scanShown(&flash, &ff, txt, sizeof(txt)))
        {
            if (!flash)
            {
                _ui_drawScanning(y, h, txt);
                return;
            }
            /* The frequency reached, alone, as a VFO shows it. */
            want_title = false;
            want_num = false;
            want_freq = true;
            freq = ff;
        }
    }

    label[0] = '\0';
    num[0] = '\0';
    if (want_title)
    {
        sniprintf(label, sizeof(label), "%s",
                  (plab[0] != '\0') ? plab : ch->name);
        kind[n] = INFO_TITLE;
        /* Width must not shrink the font: the label is clipped later. */
        text[n] = "M";
        is_freq[n] = false;
        n++;
    }
    if (want_freq)
    {
        kind[n] = INFO_FREQ;
        text[n] = "";
        is_freq[n] = true;
        n++;
    }
    if (want_num)
    {
        sniprintf(num, sizeof(num), "%u",
                  _ui_memNumber(ch == &last_state.dw_channel, index));
        kind[n] = INFO_NUM;
        text[n] = num;
        is_freq[n] = false;
        n++;
    }
    if (n == 0)
    {
        kind[n] = INFO_FREQ;
        text[n] = "";
        is_freq[n] = true;
        n++;
    }

    if (n == 0 || h < 8)
        return;

    /*
     * Two lines in a dual-watch panel stay at 8 pt so the frequency
     * remains readable. A single line, or the tall main screen, may grow.
     */
    {
        fontSize_t max_fs = FONT_SIZE_16PT;

        if (n >= 2 && h <= 36)
            max_fs = FONT_SIZE_8PT;
        _ui_fitInfoFonts(fs, n, h, text, is_freq, freq, max_fs);
        /*
         * A memory channel's label is the large line, its frequency a
         * small one under it (the label shrinks, then scrolls, when long).
         */
        if (mem && label[0] != '\0' && plab[0] == '\0')
        {
            for (int i = 0; i < n; i++)
            {
                if (kind[i] != INFO_TITLE && fs[i] > FONT_SIZE_8PT)
                    fs[i] = FONT_SIZE_8PT;
            }
        }
    }

    uint16_t sum = 0;
    for (int i = 0; i < n; i++)
        sum = (uint16_t)(sum + gfx_getFontAscent(fs[i]) +
                         gfx_getFontDescent(fs[i]));
    if (n > 1)
        sum = (uint16_t)(sum + gap * (uint16_t)(n - 1));

    uint16_t top = y;
    if (h > sum)
        top = (uint16_t)(y + (h - sum) / 2);

    /*
     * Baseline is the bottom of a capital. Keep that bottom inside
     * this panel so VFO A cannot paint across the divider into VFO B.
     */
    uint16_t cursor = top;
    uint16_t limit = (uint16_t)(y + h);
    for (int i = 0; i < n; i++)
    {
        uint8_t asc = gfx_getFontAscent(fs[i]);
        uint8_t desc = gfx_getFontDescent(fs[i]);

        if ((uint16_t)(cursor + asc + desc) > limit)
            break;

        uint16_t base = (uint16_t)(cursor + asc);
        if (kind[i] == INFO_FREQ)
            _ui_drawMhzCentered(base, fs[i], freq);
        else if (kind[i] == INFO_NUM)
            _ui_drawTitleLine(base, fs[i], num);
        else
            _ui_drawTitleLine(base, fs[i], label);
        cursor = (uint16_t)(base + desc + gap);
    }
}

/*
 * Caller card, drawn while a digital call is received in D-STAR, NXDN,
 * C4FM, dPMR, DMR or Auto. It only reads what the receiver publishes:
 * the peer text of rtxStatus_t (dv_rx), the channel and, in Auto, what
 * the detector found. M17 and TETRA keep their own call screens.
 */
#define CALL_CHIPS 5
#define CALL_OTHERS 3           /* DMR has one other timeslot, TETRA three */

typedef struct
{
    uint8_t mode;               /* OPMODE_* heard, Auto resolved */
    char    caller[22];
    char    name[22];
    char    dest[26];
    char    msg[22];            /* D-STAR slow-data message */
    char    chips[CALL_CHIPS][18];
    uint8_t nchips;
    uint8_t chip_hl;            /* Chips not as the channel: bit per chip */
    bool    dest_hl;            /* Destination not the channel's */
    char    other[CALL_OTHERS][34]; /* Other timeslots, under a line */
}
callCard_t;

/* Background of what is heard but not as the channel is set (Moni) */
static const color_t card_hl = { 255, 170, 0, 255 };

#ifdef CONFIG_DMR_RX
/*
 * The caller of the other timeslot: its callsign from the contacts, else
 * its ID. One lookup per caller (the card is drawn every second).
 */
static const char *_ui_dmrCaller(uint32_t src)
{
    static uint32_t last_src;
    static char last_txt[12];

    if (src == 0)
        return "";
    if (src != last_src)
    {
        last_src = src;
        sniprintf(last_txt, sizeof(last_txt), "%lu", (unsigned long)src);
#ifdef CONFIG_CONTACTS_DB
        dbContact_t ct;

        if (contacts_findById(ui_contactModeOf(OPMODE_DMR), src, &ct) &&
            ct.call[0] != '\0')
            sniprintf(last_txt, sizeof(last_txt), "%s", ct.call);
#endif
    }
    return last_txt;
}

/*
 * "TS2 TG91 F4ABC", "TS2 ID2081234 2087654" or "TS2 busy": the other
 * timeslot, with its caller: the callsign when known, else the ID
 */
static void _ui_dmrOtherText(char *buf, size_t len, const struct dmrCall *c)
{
    if (c->ids)
        sniprintf(buf, len, "TS%u %s%lu %s", (unsigned)c->slot,
                  c->group ? "TG" : "ID", (unsigned long)c->dst,
                  _ui_dmrCaller(c->src));
    else
        sniprintf(buf, len, "TS%u busy", (unsigned)c->slot);
}

/*
 * The other timeslot busy while nothing is heard on the channel's (Moni
 * TS off, or nothing on this one): for the line under the frequency.
 */
static bool _ui_dmrOtherIdle(char *buf, size_t len)
{
    const channel_t *ch = &last_state.channel;
    struct dmrCall bc;

    if (ch->mode != OPMODE_DMR || last_state.settings.dmrOtherTsOff ||
        last_state.settings.dual_watch)
        return false;
    unsigned ts = ((ch->nxdn_96 & 0xA0u) == 0xA0u) ? 1u : 2u;
    if (!dmrStatus_busySlot((uint8_t)ts, getTick(), &bc))
        return false;
    _ui_dmrOtherText(buf, len, &bc);
    return true;
}
#endif

/* Call timing and the last call heard: a few bytes, no list. */
static bool      call_on;
static long long call_start;
static long long call_drawn_sec = -1;
static char      lh_text[21];
static uint8_t   lh_mode;
static long long lh_end;
static bool      lh_visible;    /* drawn on the last main screen */

#define LAST_HEARD_MAX_MS (60LL * 60LL * 1000LL)

static color_t _ui_modeColour(uint8_t mode)
{
    return ui_modeColour(mode);
}

static const char *_ui_modeShortName(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_DMR:
            return "DMR";
        case OPMODE_NXDN:
            return "NXDN";
        case OPMODE_YSF:
            return "C4FM";
        case OPMODE_DSTAR:
            return "D-STAR";
        case OPMODE_DPMR:
            return "dPMR";
        case OPMODE_M17:
            return "M17";
#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
            return "TETRA";
#endif
#ifdef CONFIG_P25_RX
        case OPMODE_P25:
            return "P25";
#endif
        default:
            return "";
    }
}

/*
 * Peer text of the call being received, and its mode. Auto resolves
 * to the mode heard.
 */
static bool _ui_callSource(uint8_t *mode, char *text, size_t len)
{
#ifdef PLATFORM_LINUX
    if (emulator_fakeCall(mode, text, len))
        return true;
#endif
#ifdef CONFIG_M17
    /* M17: the LSF heard, "SRC > DST" (Auto: once handed to M17) */
    if (last_state.channel.mode == OPMODE_M17 ||
        (last_state.channel.mode == OPMODE_AUTO && rtx_autoM17()))
    {
        rtxStatus_t st = *rtx_getStatus();

        if ((st.opMode != OPMODE_M17 && !rtx_autoM17()) || !st.lsfOk)
            return false;
        *mode = OPMODE_M17;
        sniprintf(text, len, "%.9s > %.9s",
                  (st.M17_src[0] != '\0') ? st.M17_src : "---",
                  st.M17_dst);
        return true;
    }
#endif
#ifdef CONFIG_TETRA
    /* TETRA: talking party and called group ("G" GSSI) or ISSI */
    if (last_state.channel.mode == OPMODE_TETRA)
    {
        struct tetraStatus ts;
        char who[12];

        tetra_getStatus(&ts);
        if (!_ui_tetraCallShown(&ts))
            return false;
        *mode = OPMODE_TETRA;
        if (ts.talker != 0)
            sniprintf(who, sizeof(who), "%lu", (unsigned long)ts.talker);
        else
            sniprintf(who, sizeof(who), "---");
        if (ts.callDst != 0)
            sniprintf(text, len, "%s > %s%lu", who, ts.callGroup ? "G" : "",
                      (unsigned long)ts.callDst);
        else
            sniprintf(text, len, "%s", who);
        return true;
    }
#endif
#ifdef CONFIG_P25_RX
    /* P25: the unit talking and its talkgroup ("TG") or the unit called */
    if (last_state.channel.mode == OPMODE_P25 ||
        (last_state.channel.mode == OPMODE_AUTO && rtx_autoP25()))
    {
        struct p25Status ps;
        const struct p25StatusCall *pc;
        char who[12];

        p25_getStatus(&ps);
        pc = p25_shownCall(&ps, getTick());
        if (pc == NULL)
            return false;
        *mode = OPMODE_P25;
        if (pc->call.ids && pc->call.src != 0)
            sniprintf(who, sizeof(who), "%lu", (unsigned long)pc->call.src);
        else
            sniprintf(who, sizeof(who), "---");
        if (pc->call.ids || pc->call.dstKnown)
            sniprintf(text, len, "%s > %s%lu", who,
                      pc->call.group ? "TG" : "",
                      (unsigned long)pc->call.dst);
        else
            sniprintf(text, len, "%s", who);
        return true;
    }
#endif
#if defined(CONFIG_DSTAR) || defined(CONFIG_NXDN) || defined(CONFIG_DPMR) || defined(CONFIG_YSF) || defined(CONFIG_DMR)
    {
        uint8_t m = last_state.channel.mode;
        rtxStatus_t st;

        if (m != OPMODE_DSTAR && m != OPMODE_NXDN && m != OPMODE_DPMR &&
            m != OPMODE_YSF && m != OPMODE_DMR
#ifdef CONFIG_DVAUTO
            && m != OPMODE_AUTO
#endif
            )
            return false;

        st = *rtx_getStatus();
        if (!st.dv_synced || st.dv_rx[0] == '\0')
            return false;
#ifdef CONFIG_DVAUTO
        if (m == OPMODE_AUTO && rtx_autoDmr())
            m = OPMODE_DMR;
        else if (m == OPMODE_AUTO)
        {
            switch (dv_link_auto_heard())
            {
                case DV_HEARD_DSTAR:
                    m = OPMODE_DSTAR;
                    break;
                case DV_HEARD_NXDN:
                    m = OPMODE_NXDN;
                    break;
                case DV_HEARD_YSF:
                    m = OPMODE_YSF;
                    break;
                case DV_HEARD_DMR:
                    m = OPMODE_DMR;
                    break;
                default:
                    return false;
            }
        }
#endif
        *mode = m;
        sniprintf(text, len, "%s", st.dv_rx);
        return true;
    }
#else
    (void)mode;
    (void)text;
    (void)len;
    return false;
#endif
}

/* Copy at most len-1 bytes of [from, to), trimmed of spaces. */
static void _ui_copyTrim(char *dst, size_t len, const char *from,
                         const char *to)
{
    size_t n = 0;

    while (from < to && *from == ' ')
        from++;
    while (to > from && to[-1] == ' ')
        to--;
    while (from < to && n + 1 < len)
        dst[n++] = *from++;
    dst[n] = '\0';
}

static bool _ui_allDigits(const char *s)
{
    if (*s == '\0')
        return false;
    for (; *s != '\0'; s++)
    {
        if (*s < '0' || *s > '9')
            return false;
    }
    return true;
}

static void _ui_addChip(callCard_t *c, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void _ui_addChip(callCard_t *c, const char *fmt, ...)
{
    va_list ap;

    if (c->nchips >= CALL_CHIPS)
        return;
    va_start(ap, fmt);
    vsniprintf(c->chips[c->nchips], sizeof(c->chips[0]), fmt, ap);
    va_end(ap);
    if (c->chips[c->nchips][0] != '\0')
        c->nchips++;
}

/* "F4ALT  B" -> "F4ALT B" */
static void _ui_squeeze(char *dst, size_t len, const char *src, size_t max)
{
    size_t n = 0;
    bool space = false;

    for (size_t i = 0; i < max && src[i] != '\0' && n + 1 < len; i++)
    {
        if (src[i] == ' ')
        {
            space = (n > 0);
            continue;
        }
        if (space && n + 2 < len)
            dst[n++] = ' ';
        space = false;
        dst[n++] = src[i];
    }
    dst[n] = '\0';
}

#ifdef CONFIG_CONTACTS_DB
/* First word of a peer text, for a callsign lookup. */
static void _ui_firstWord(char *dst, size_t len, const char *src)
{
    size_t n = 0;

    while (*src == ' ')
        src++;
    while (src[n] != '\0' && src[n] != ' ' && src[n] != '/' && n + 1 < len)
    {
        dst[n] = src[n];
        n++;
    }
    dst[n] = '\0';
}

/* A DMR name the decoder printed from the radio's own contact list. */
static bool _ui_dmrConfigName(const char *name, uint32_t *id)
{
#ifdef CONFIG_DMR
    size_t sl = strlen(name);

    for (int i = 0; i < DMR_CONTACT_MAX; i++)
    {
        const dmrEntry_t *e = &last_state.dmr.contacts[i];

        /* The decoder cuts names to 11 characters. */
        if (e->id != 0 && sl > 0 && sl <= sizeof(e->name) &&
            strncmp(e->name, name, sl) == 0 &&
            (sl >= 11 || sl == sizeof(e->name) || e->name[sl] == '\0'))
        {
            if (id != NULL)
                *id = e->id & DMR_ID_MAX;
            return true;
        }
    }
#else
    (void)name;
    (void)id;
#endif
    return false;
}

/* The station heard, as the contacts database identifies it. */
static bool _ui_peerContact(uint8_t opmode, const char *src, dbContact_t *ct)
{
    uint8_t cmode = ui_contactModeOf(opmode);
    char word[16];

    if (cmode == CONTACT_ANY_MODE || src[0] == '\0')
        return false;
    if (_ui_allDigits(src))
        return contacts_findById(cmode, (uint32_t)strtoul(src, NULL, 10),
                                 ct);
    _ui_firstWord(word, sizeof(word), src);
    if (word[0] == '\0' || strcmp(word, "---") == 0)
        return false;

    return contacts_findByCall(cmode, word, ct);
}

/*
 * Names from the contacts database. The radio's own DMR contacts come
 * first: the decoder already printed their names.
 */
static void _ui_callContacts(callCard_t *c, const char *src,
                             const char *dst)
{
    dbContact_t ct;
    uint8_t cmode = ui_contactModeOf(c->mode);

    if (cmode == CONTACT_ANY_MODE)
        return;

    if (!(c->mode == OPMODE_DMR && !_ui_allDigits(src)) &&
        _ui_peerContact(c->mode, src, &ct))
    {
        if (ct.call[0] != '\0')
            sniprintf(c->caller, sizeof(c->caller), "%s", ct.call);
        if (ct.name[0] != '\0' && ct.city[0] != '\0')
            sniprintf(c->name, sizeof(c->name), "%.12s, %.7s", ct.name,
                      ct.city);
        else if (ct.name[0] != '\0' || ct.city[0] != '\0')
            sniprintf(c->name, sizeof(c->name), "%s",
                      ct.name[0] ? ct.name : ct.city);
        if (c->mode == OPMODE_DPMR && _ui_allDigits(src))
            _ui_addChip(c, "ID %s", src);
    }

    /* Talkgroup or called station */
    {
        const char *num = NULL;

        if (c->mode == OPMODE_DMR && strncmp(dst, "TG", 2) == 0 &&
            _ui_allDigits(dst + 2))
            num = dst + 2;
        else if (c->mode != OPMODE_DSTAR && c->mode != OPMODE_YSF &&
                 _ui_allDigits(dst))
            num = dst;

        if (num != NULL &&
            contacts_findById(cmode, (uint32_t)strtoul(num, NULL, 10), &ct))
        {
            const char *label = ct.name[0] ? ct.name : ct.call;

            if (label[0] != '\0')
            {
                size_t dl = strlen(c->dest);

                /* Cut to the card width when drawn. */
                if (dl + 2 < sizeof(c->dest))
                    sniprintf(c->dest + dl, sizeof(c->dest) - dl, " %.*s",
                              (int)(sizeof(c->dest) - dl - 2), label);
            }
        }
    }
}

/*
 * The station of the last-heard line, for a long OK on it: the contact
 * when the database has it, else a new one with its mode, ID or
 * callsign. @return false when the line is not on screen.
 */
bool _ui_lastHeardShown(void)
{
    return lh_visible && !call_on && lh_text[0] != '\0' &&
           ui_contactModeOf(lh_mode) != CONTACT_ANY_MODE;
}

bool _ui_lastHeardContact(dbContact_t *ct, bool *known)
{
    char text[24];
    char src[22] = { 0 };
    const char *gt;
    const char *sp;
    uint8_t cmode = ui_contactModeOf(lh_mode);
    uint32_t id = 0;

    if (!lh_visible || call_on || lh_text[0] == '\0' ||
        cmode == CONTACT_ANY_MODE)
        return false;

    sniprintf(text, sizeof(text), "%s", lh_text);
    gt = strchr(text, '>');
    sp = (gt != NULL) ? gt : strchr(text, ' ');
    if (sp == NULL)
        sp = text + strlen(text);
    _ui_copyTrim(src, sizeof(src), text, sp);

    *known = _ui_peerContact(lh_mode, src, ct);
    if (*known)
        return true;

    memset(ct, 0, sizeof(*ct));
    ct->mode = cmode;
    if (_ui_allDigits(src))
    {
        ct->id = (uint32_t)strtoul(src, NULL, 10);
    }
    else if (strncmp(src, "dg", 2) != 0 && strcmp(src, "DMR") != 0 &&
             (gt != NULL || lh_mode == OPMODE_YSF))
    {
        char word[16];

        /* A DMR name of the radio's list gives its ID too. */
        if (lh_mode == OPMODE_DMR && _ui_dmrConfigName(src, &id))
            ct->id = id;
        _ui_firstWord(word, sizeof(word), src);
        sniprintf(ct->call, sizeof(ct->call), "%.*s", CONTACT_CALL_LEN,
                  word);
    }
    return true;
}
#endif

/*
 * D-STAR card from the header fields the decoder publishes in
 * rtxStatus_t (dstar_my, dstar_sfx, dstar_ur, dstar_rpt1, dstar_rpt2:
 * NUL-terminated, no trailing spaces, filled on each header, including
 * the slow-data header of a late entry, emptied at the end of the call).
 * Callsign and suffix big ("F4NLD/ID52"), then "RPT1 > RPT2" on the name
 * line, the slow-data message (msg, may be NULL) and "> UR".
 *
 * @return false when the callsign is empty: dv_rx is used instead.
 */
static bool _ui_dstarFields(callCard_t *c, const char *my, const char *sfx,
                            const char *ur, const char *r1, const char *r2,
                            const char *msg)
{
    char rpt1[12];
    char rpt2[12];

    if (my == NULL || my[0] == '\0')
        return false;
    if (sfx != NULL && sfx[0] != '\0')
        sniprintf(c->caller, sizeof(c->caller), "%.8s/%.4s", my, sfx);
    else
        sniprintf(c->caller, sizeof(c->caller), "%.8s", my);
    if (ur != NULL && ur[0] != '\0')
        sniprintf(c->dest, sizeof(c->dest), "%.8s", ur);
    /* The chip row has no room for them: repeaters on the name line. */
    _ui_squeeze(rpt1, sizeof(rpt1), (r1 != NULL) ? r1 : "", 8);
    _ui_squeeze(rpt2, sizeof(rpt2), (r2 != NULL) ? r2 : "", 8);
    if (rpt1[0] != '\0' && rpt2[0] != '\0')
        sniprintf(c->name, sizeof(c->name), "%s > %s", rpt1, rpt2);
    else if (rpt1[0] != '\0' || rpt2[0] != '\0')
        sniprintf(c->name, sizeof(c->name), "RPT %s", rpt1[0] ? rpt1 : rpt2);
    if (msg != NULL)
    {
        /* 20 characters, trailing spaces dropped. */
        size_t n = strnlen(msg, 20);

        while (n > 0 && msg[n - 1] == ' ')
            n--;
        sniprintf(c->msg, sizeof(c->msg), "%.*s", (int)n, msg);
    }
    return true;
}

/* Fill the card from the decoder text, the channel and Auto. */
#ifdef CONFIG_TETRA
/* Label of a group of the TETRA directory, NULL if it has none. */
static const char *_ui_tetraGroupLabel(uint32_t gssi)
{
    for (int i = 0; i < TETRA_GROUP_MAX; i++)
    {
        const tetraGroup_t *g = &last_state.tetra_groups[i];

        if (g->gssi == gssi && gssi != 0 && g->name[0] != '\0')
            return g->name;
    }
    return NULL;
}

/*
 * The talker of another timeslot: callsign from the contacts, else its ISSI.
 * One lookup per talker and timeslot (the card is drawn every second).
 */
static const char *_ui_tetraCaller(uint32_t ssi, uint8_t tn)
{
    static uint32_t last_ssi[TETRA_SLOTS];
    static char last_txt[TETRA_SLOTS][12];
    unsigned k = (unsigned)(tn - 1) % TETRA_SLOTS;

    if (ssi == 0)
        return "";
    if (ssi != last_ssi[k])
    {
        last_ssi[k] = ssi;
        sniprintf(last_txt[k], sizeof(last_txt[k]), "%lu",
                  (unsigned long)ssi);
#ifdef CONFIG_CONTACTS_DB
        dbContact_t ct;

        if (contacts_findById(ui_contactModeOf(OPMODE_TETRA), ssi, &ct) &&
            ct.call[0] != '\0')
            sniprintf(last_txt[k], sizeof(last_txt[k]), "%s", ct.call);
#endif
    }
    return last_txt[k];
}

/*
 * The other busy timeslots, as in DMR: "TS3 G 1234 F4ABC", "TS3 1234567
 * F4ABC" (individual call); what is not known is left out, "TS3 busy" or
 * "TS3 encrypted" when nothing is.
 */
static void _ui_tetraOthers(callCard_t *c)
{
    struct tetraSlotCall o[TETRA_SLOTS_OTHERS];
    unsigned n = tetra_getOthers(o);

    for (unsigned i = 0; i < n && i < CALL_OTHERS; i++)
    {
        const char *who = _ui_tetraCaller(o[i].talker, o[i].tn);

        if (o[i].dst != 0)
            sniprintf(c->other[i], sizeof(c->other[i]), "TS%u %s%lu %s%s",
                      (unsigned)o[i].tn, o[i].group ? "G " : "",
                      (unsigned long)o[i].dst, who,
                      o[i].encrypted ? " enc" : "");
        else
            sniprintf(c->other[i], sizeof(c->other[i]), "TS%u %s",
                      (unsigned)o[i].tn,
                      o[i].encrypted ? "encrypted" : "busy");
    }
}
#endif

static bool _ui_callCard(callCard_t *c)
{
    char text[24];
    char src[22] = { 0 };
    char dst[22] = { 0 };
    char extra[22] = { 0 };
    const char *gt;
    const channel_t *ch = &last_state.channel;
    uint8_t mode;

    if (!_ui_callSource(&mode, text, sizeof(text)))
        return false;

    memset(c, 0, sizeof(*c));
    c->mode = mode;

    /* "SRC > DST extra" or "SRC extra" */
    gt = strchr(text, '>');
    if (gt != NULL)
    {
        const char *rest = gt + 1;
        const char *sp;

        _ui_copyTrim(src, sizeof(src), text, gt);
        while (*rest == ' ')
            rest++;
        sp = strchr(rest, ' ');
        if (sp == NULL || mode == OPMODE_DMR || mode == OPMODE_DSTAR ||
            mode == OPMODE_M17
#ifdef CONFIG_TETRA
            || mode == OPMODE_TETRA
#endif
#ifdef CONFIG_P25_RX
            || mode == OPMODE_P25
#endif
            )
            sp = rest + strlen(rest);
        _ui_copyTrim(dst, sizeof(dst), rest, sp);
        _ui_copyTrim(extra, sizeof(extra), sp, sp + strlen(sp));
    }
    else
    {
        const char *sp = strchr(text, ' ');

        if (sp == NULL)
            sp = text + strlen(text);
        _ui_copyTrim(src, sizeof(src), text, sp);
        _ui_copyTrim(extra, sizeof(extra), sp, sp + strlen(sp));
    }

    _ui_addChip(c, "%s", _ui_modeShortName(mode));

    switch (mode)
    {
        case OPMODE_DMR:
        {
            uint8_t flags = ch->nxdn_96;
            const char *sp = strchr(src, ' ');
            unsigned ts = ((flags & 0xA0u) == 0xA0u) ? 1u : 2u;
            unsigned cc = (flags & 0x80u) ? (unsigned)(flags & 15u) : 1u;
            char other[34] = "";
            bool ts_hl = false;

#ifdef CONFIG_DVAUTO
            if (ch->mode == OPMODE_AUTO)
            {
                dvAutoDet_t det;

                if (dv_link_auto_detected(&det) == 0)
                    flags = det.dmr_flags;
            }
#endif
#ifdef CONFIG_DMR_RX
            {
                /* UI thread only: off its stack, which is deep here */
                static struct dmrStatus ds;
                const struct dmrStatusCall *sc;

                dmr_getStatus(&ds);
                sc = dmr_shownCall(&ds, getTick());
                if (sc != NULL) {
                    /*
                     * Heard through Moni TS or Moni TG, not as the channel
                     * is set: that timeslot, that talkgroup stand out
                     */
                    if (ch->mode == OPMODE_DMR &&
                        (sc->call.slot == 1 || sc->call.slot == 2) &&
                        sc->call.slot != ts)
                        ts_hl = true;
                    if (ch->mode == OPMODE_DMR && sc->call.ids &&
                        sc->call.group && !dmrStatus_listed(&sc->call))
                        c->dest_hl = true;
                    if (sc->call.slot == 1 || sc->call.slot == 2)
                        ts = sc->call.slot;
                    cc = sc->call.colourCode;
                } else if (ds.ccKnown) {
                    cc = ds.colourCode;
                }
                /*
                 * The other timeslot busy while this one is heard: shown
                 * smaller (Settings > Digital > DMR > Other TS), also
                 * with Moni TS off, where it is not played
                 */
                const struct dmrStatusCall *oc =
                    last_state.settings.dmrOtherTsOff
                        ? NULL
                        : dmr_otherCall(&ds, getTick());
                if (oc != NULL)
                    _ui_dmrOtherText(other, sizeof(other), &oc->call);
                else if (!last_state.settings.dmrOtherTsOff)
                {
                    struct dmrCall bc;

                    if (dmrStatus_busySlot((uint8_t)ts, getTick(), &bc))
                        _ui_dmrOtherText(other, sizeof(other), &bc);
                }
            }
#endif

            if (gt == NULL && strcmp(src, "DMR") == 0)
                sniprintf(src, sizeof(src), "---");

            /* A contact name "CALL Name": callsign big, name below. */
            if (sp != NULL)
            {
                _ui_copyTrim(c->caller, sizeof(c->caller), src, sp);
                _ui_copyTrim(c->name, sizeof(c->name), sp,
                             src + strlen(src));
            }
            else
            {
                sniprintf(c->caller, sizeof(c->caller), "%s", src);
            }

            if (strncmp(dst, "TG", 2) == 0 && _ui_allDigits(dst + 2))
                sniprintf(c->dest, sizeof(c->dest), "TG %s", dst + 2);
            else if (_ui_allDigits(dst))
                sniprintf(c->dest, sizeof(c->dest), "ID %s", dst);
            else
                sniprintf(c->dest, sizeof(c->dest), "%s", dst);

            if (ts_hl)
                c->chip_hl |= (uint8_t)(1u << c->nchips);
            _ui_addChip(c, "TS%u", ts);
            _ui_addChip(c, "CC%u", cc);
            if (_ui_allDigits(src))
            {
                _ui_addChip(c, "ID %s", src);
            }
            else
            {
                /* The decoder showed a contact: give its ID too. */
                for (int i = 0; i < DMR_CONTACT_MAX; i++)
                {
                    const dmrEntry_t *e = &last_state.dmr.contacts[i];

                    size_t sl = strlen(src);

                    /* The decoder cuts names to 11 characters. */
                    if (e->id != 0 && sl <= sizeof(e->name) &&
                        strncmp(e->name, src, sl) == 0 &&
                        (sl >= 11 || sl == sizeof(e->name) ||
                         e->name[sl] == '\0'))
                    {
                        _ui_addChip(c, "ID %lu", (unsigned long)e->id);
                        break;
                    }
                }
            }
            if (_ui_allDigits(dst))
                _ui_addChip(c, "Private");
            /* A line of its own, under the destination */
            if (other[0] != '\0')
                sniprintf(c->other[0], sizeof(c->other[0]), "%s", other);
            break;
        }

        case OPMODE_NXDN:
        {
            bool nx96 = (ch->nxdn_96 & 0x40u) != 0;

#ifdef CONFIG_DVAUTO
            if (ch->mode == OPMODE_AUTO)
                nx96 = false;
#endif
            sniprintf(c->caller, sizeof(c->caller), "%s",
                      (gt != NULL) ? src : "---");
            if (dst[0] != '\0')
                sniprintf(c->dest, sizeof(c->dest), "TG %s", dst);
            if (extra[0] == 'r' && _ui_allDigits(extra + 1))
                _ui_addChip(c, "RAN %s", extra + 1);
            else if (gt == NULL && src[0] == 'r' && _ui_allDigits(src + 1))
                _ui_addChip(c, "RAN %s", src + 1);
            _ui_addChip(c, "%s", nx96 ? "96" : "48");
            if (gt != NULL)
                _ui_addChip(c, "SRC %s", src);
            break;
        }

        case OPMODE_YSF:
        {
            const char *dg = NULL;

            /*
             * The decoder gives the source callsign from the header
             * only: joined late, or with the header lost, there is just
             * the DG-ID. Show it in place of the callsign rather than
             * dashes; the callsign replaces it as soon as it comes.
             */
            if (strncmp(src, "dg", 2) == 0 && _ui_allDigits(src + 2))
            {
                dg = src + 2;
                sniprintf(c->caller, sizeof(c->caller), "DG-ID %s", dg);
                sniprintf(c->name, sizeof(c->name), "No callsign yet");
            }
            else
            {
                sniprintf(c->caller, sizeof(c->caller), "%s", src);
                if (strncmp(extra, "dg", 2) == 0 && _ui_allDigits(extra + 2))
                {
                    dg = extra + 2;
                    _ui_addChip(c, "DG-ID %s", dg);
                }
            }
            break;
        }

        case OPMODE_DSTAR:
        {
            /* The header fields of the call heard, when there are. */
            rtxStatus_t ds = *rtx_getStatus();
            char dmsg[21] = { 0 };

            memcpy(dmsg, ds.dstar_msg, sizeof(dmsg));
            dmsg[sizeof(dmsg) - 1] = '\0';
#ifdef PLATFORM_LINUX
            emulator_fakeDstar(ds.dstar_my, ds.dstar_sfx, ds.dstar_ur,
                               ds.dstar_rpt1, ds.dstar_rpt2);
            emulator_fakeDstarMsg(dmsg);
#endif
            if (_ui_dstarFields(c, ds.dstar_my, ds.dstar_sfx, ds.dstar_ur,
                                ds.dstar_rpt1, ds.dstar_rpt2, dmsg))
                break;

            /*
             * No header yet (late entry): dv_rx holds "MY > UR" when the
             * header came, the slow-data message alone, or "D-STAR"
             * from the resync until either comes. The message
             * is no callsign: it goes on its own line, under a caller
             * still unknown, and the receiver's own RPT1/RPT2 settings
             * are not shown as if heard.
             */
            if (gt == NULL)
            {
                sniprintf(c->caller, sizeof(c->caller), "---");
                sniprintf(c->name, sizeof(c->name), "No callsign yet");
                /* "D-STAR": in sync, nothing heard yet but the voice. */
                if (dmsg[0] != '\0')
                    sniprintf(c->msg, sizeof(c->msg), "%s", dmsg);
                else if (strcmp(text, "D-STAR") != 0)
                    sniprintf(c->msg, sizeof(c->msg), "%.20s", text);
                break;
            }
            sniprintf(c->caller, sizeof(c->caller), "%s", src);
            if (dst[0] != '\0')
                sniprintf(c->dest, sizeof(c->dest), "%s", dst);
            sniprintf(c->msg, sizeof(c->msg), "%s", dmsg);
#ifdef CONFIG_DVAUTO
            {
                dvAutoDet_t det;
                char rpt1[12];
                char rpt2[12];

                if (ch->mode == OPMODE_AUTO &&
                    dv_link_auto_detected(&det) == 0 &&
                    det.heard == DV_HEARD_DSTAR)
                {
                    _ui_squeeze(rpt1, sizeof(rpt1), det.dstar_rpt1, 8);
                    _ui_squeeze(rpt2, sizeof(rpt2), det.dstar_rpt2, 8);
                    if (rpt1[0] != '\0' && rpt2[0] != '\0')
                        sniprintf(c->name, sizeof(c->name), "%s > %s",
                                  rpt1, rpt2);
                }
            }
#endif
            break;
        }

#ifdef CONFIG_M17
        case OPMODE_M17:
        {
            rtxStatus_t st = *rtx_getStatus();
            char mod = _ui_rxModuleLetter(dst);

            sniprintf(c->caller, sizeof(c->caller), "%s", src);
            if (dst[0] == '\0' || strcmp(dst, "ALL") == 0)
                sniprintf(c->dest, sizeof(c->dest), "ALL");
            else
                sniprintf(c->dest, sizeof(c->dest), "%s", dst);
            if ((st.opMode == OPMODE_M17 || rtx_autoM17()) && st.lsfOk)
            {
                _ui_addChip(c, "CAN %u", (unsigned)st.M17_can_rx);
                if (mod == 0)
                    mod = _ui_rxModuleLetter(st.M17_refl);
                if (st.M17_link[0] != '\0')
                    sniprintf(c->name, sizeof(c->name), "via %.9s",
                              st.M17_link);
                if (st.M17_meta_text[0] != '\0')
                    sniprintf(c->msg, sizeof(c->msg), "%.21s",
                              st.M17_meta_text);
            }
            if (mod != 0)
                _ui_addChip(c, "Module %c", mod);
            /* A callsign: not looked up as a number */
            dst[0] = '\0';
            break;
        }
#endif

#ifdef CONFIG_TETRA
        case OPMODE_TETRA:
        {
            struct tetraStatus ts;
            bool grp = (dst[0] == 'G');
            const char *num = grp ? dst + 1 : dst;

            tetra_getStatus(&ts);
            sniprintf(c->caller, sizeof(c->caller), "%s", src);
            if (num[0] != '\0' && _ui_allDigits(num))
            {
                uint32_t id = (uint32_t)strtoul(num, NULL, 10);
                const char *label = grp ? _ui_tetraGroupLabel(id) : NULL;

                if (label != NULL)
                {
                    /* The label set in Settings > TETRA > Groups */
                    sniprintf(c->dest, sizeof(c->dest), "%.16s", label);
                    _ui_addChip(c, "GSSI %lu", (unsigned long)id);
                }
                else
                {
                    sniprintf(c->dest, sizeof(c->dest), "%s %lu",
                              grp ? "GSSI" : "ISSI", (unsigned long)id);
                }
                /* Contacts: the database looks up the bare number */
                memmove(dst, num, strlen(num) + 1);
                if (label != NULL)
                    dst[0] = '\0';
            }
            if (ts.tn != 0)
                _ui_addChip(c, "TS%u", (unsigned)ts.tn);
            if (!last_state.settings.dmrOtherTsOff)
                _ui_tetraOthers(c);
            if (ts.sync && ts.dmo)
                _ui_addChip(c, "DMO");
            else if (ts.sync && ts.cell)
                _ui_addChip(c, "%u-%u", (unsigned)ts.mcc, (unsigned)ts.mnc);
            if (ts.callEncrypted)
                _ui_addChip(c, "Encrypted");
            else if (ts.sync && !ts.voice)
                _ui_addChip(c, "Idle");
            break;
        }
#endif

#ifdef CONFIG_P25_RX
        case OPMODE_P25:
        {
            struct p25Status ps;
            const struct p25StatusCall *pc;

            p25_getStatus(&ps);
            pc = p25_shownCall(&ps, getTick());
            sniprintf(c->caller, sizeof(c->caller), "%s", src);
            if (strncmp(dst, "TG", 2) == 0 && _ui_allDigits(dst + 2))
                sniprintf(c->dest, sizeof(c->dest), "TG %s", dst + 2);
            else if (dst[0] != '\0' && _ui_allDigits(dst))
                sniprintf(c->dest, sizeof(c->dest), "Unit %s", dst);
            if (pc != NULL)
            {
                _ui_addChip(c, "NAC %03X", (unsigned)(pc->call.nac & 0xFFFu));
                if (pc->call.emergency)
                    _ui_addChip(c, "Emergency");
                if (pc->call.encKnown && pc->call.encrypted)
                    _ui_addChip(c, "Encrypted");
            }
            if (ps.followHz != 0)
                _ui_addChip(c, "Trunked");
            break;
        }
#endif

        default:
            /* dPMR: own and called IDs */
            sniprintf(c->caller, sizeof(c->caller), "%s", src);
            if (dst[0] != '\0')
            {
                sniprintf(c->dest, sizeof(c->dest), "ID %s", dst);
                _ui_addChip(c, "CALLED %s", dst);
            }
            break;
    }

#ifdef CONFIG_CONTACTS_DB
    _ui_callContacts(c, src, dst);
#endif
#ifdef CONFIG_NXDN
    /*
     * The talker alias the station sends goes before its ID and before
     * the contact's name; the ID moves to the line below.
     */
    if (mode == OPMODE_NXDN)
    {
        rtxStatus_t nx = *rtx_getStatus();

        if (nx.nxdn_alias[0] != '\0')
        {
            sniprintf(c->caller, sizeof(c->caller), "%.14s", nx.nxdn_alias);
            if (gt != NULL && _ui_allDigits(src))
                sniprintf(c->name, sizeof(c->name), "ID %s", src);
            else
                c->name[0] = '\0';
        }
    }
#endif
    if (c->caller[0] == '\0')
        sniprintf(c->caller, sizeof(c->caller), "---");
    return true;
}

/*
 * Follow calls for the duration and the last-heard line. Called from
 * every main-screen draw with the call shown, or NULL.
 */
static void _ui_callTrack(const callCard_t *c)
{
    long long now = getTick();

    if (c != NULL)
    {
        uint8_t mode;
        char text[21];

        if (!call_on)
            call_start = now;
        /* "D-STAR" names nobody: the last heard keeps its caller. */
        if (_ui_callSource(&mode, text, sizeof(text)) &&
            strcmp(text, "D-STAR") != 0)
        {
            sniprintf(lh_text, sizeof(lh_text), "%s", text);
            lh_mode = mode;
            lh_end = now;
        }
    }
    call_on = (c != NULL);
}

bool _ui_callCardDue(void)
{
    long long sec = getTick() / 1000;

#ifdef CONFIG_DMR_RX
    /* The other timeslot started or ended: the line under the frequency */
    {
        /* Once per change: a text of its own, a redraw */
        static char seen[34];
        char ot[34] = "";

        if (!call_on)
            _ui_dmrOtherIdle(ot, sizeof(ot));
        if (strcmp(ot, seen) != 0)
        {
            memcpy(seen, ot, sizeof(seen));
            return true;
        }
    }
#endif
    if (!call_on && lh_end == 0)
        return false;
    /* Once a second in a call, once a minute for the last-heard age. */
    if (!call_on && (sec % 60) != 0)
        return false;
    return sec != call_drawn_sec;
}

static void _ui_drawChipsRow(uint16_t x, uint16_t x_end, uint16_t y,
                             const callCard_t *c, color_t col)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    const color_t chip_bg = ui_theme()->chip;
    uint8_t asc = gfx_getFontAscent(fs);
    uint8_t desc = gfx_getFontDescent(fs);
    uint16_t ch_h = (uint16_t)(asc + desc + 2);

    for (uint8_t i = 0; i < c->nchips; i++)
    {
        uint16_t tw = gfx_getTextWidth(fs, c->chips[i]);
        uint16_t cw = (uint16_t)(tw + 4);

        if (x + cw > x_end)
            break;
        bool hl = (c->chip_hl & (1u << i)) != 0;

        gfx_drawRect((point_t){ (int16_t)x, (int16_t)y }, cw, ch_h,
                     hl ? card_hl : (i == 0) ? col : chip_bg, true);
        gfx_print((point_t){ (int16_t)(x + 2), (int16_t)(y + 1 + asc) }, fs,
                  TEXT_ALIGN_LEFT,
                  (hl || i == 0) ? color_black : color_white,
                  "%s", c->chips[i]);
        x = (uint16_t)(x + cw + 3);
    }
}

/*
 * The card: callsign as large as fits with the call time on its right,
 * the name, the destination, then the mode chips at the bottom. Lines
 * are dropped from a short card, the chips last but one.
 */
static void _ui_drawCallCard(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                             const callCard_t *c)
{
    static const fontSize_t big_fonts[] = {
        FONT_SIZE_16PT, FONT_SIZE_12PT, FONT_SIZE_10PT, FONT_SIZE_9PT,
        FONT_SIZE_8PT, FONT_SIZE_6PT
    };
    color_t col = _ui_modeColour(c->mode);
    const color_t grey = ui_theme()->text_soft;
    uint16_t x0 = (uint16_t)(x + 6);
    uint16_t x1 = (uint16_t)(x + w - 4);
    uint16_t top = (uint16_t)(y + 2);
    uint16_t bot = (uint16_t)(y + h - 2);
    uint16_t avail = (bot > top) ? (uint16_t)(bot - top) : 0;
    fontSize_t text_fs = (h >= 80) ? FONT_SIZE_8PT : FONT_SIZE_6PT;
    uint16_t r_text = (uint16_t)(gfx_getFontAscent(text_fs) +
                                 gfx_getFontDescent(text_fs) + 2);
    uint16_t r_chip = (uint16_t)(gfx_getFontAscent(FONT_SIZE_6PT) +
                                 gfx_getFontDescent(FONT_SIZE_6PT) + 4);
    uint16_t r_big_min = (uint16_t)(gfx_getFontAscent(FONT_SIZE_8PT) +
                                    gfx_getFontDescent(FONT_SIZE_8PT) + 2);
    bool with_dest = false;
    bool with_chips = false;
    bool with_name = false;
    bool with_msg = false;
    uint8_t n_other = 0;
    bool other_line = false;
    uint16_t used = r_big_min;
    fontSize_t big = FONT_SIZE_6PT;
    char dur[8];
    char fit[34];
    uint16_t dur_w;
    uint16_t cursor;
    long long secs = (getTick() - call_start) / 1000;

    if (w < 40 || h < 14)
        return;

    /* Frame: outline and a 3 px bar in the mode colour. */
    gfx_drawRect((point_t){ (int16_t)x, (int16_t)y }, w, h, col, false);
    gfx_drawRect((point_t){ (int16_t)x, (int16_t)y }, 3, h, col, true);

    if (c->dest[0] != '\0' && used + r_text <= avail)
    {
        with_dest = true;
        used = (uint16_t)(used + r_text);
    }
    if (c->nchips > 0 && used + r_chip <= avail)
    {
        with_chips = true;
        used = (uint16_t)(used + r_chip);
    }
    /* The other timeslots, under the destination, before the name */
    uint8_t others = 0;
    while (others < CALL_OTHERS && c->other[others][0] != '\0')
        others++;
    /*
     * TETRA: up to three, with long numbers; DMR: TG and caller (a 7-digit
     * ID): smaller, so that the caller fits
     */
    fontSize_t other_fs = (others > 1 || c->mode == OPMODE_TETRA ||
                           c->mode == OPMODE_DMR)
                              ? FONT_SIZE_6PT : text_fs;
    uint16_t r_other = (uint16_t)(gfx_getFontAscent(other_fs) +
                                  gfx_getFontDescent(other_fs) + 2);
    while (with_dest && n_other < others &&
           used + r_other + (n_other == 0 ? 2 : 0) <= avail)
    {
        used = (uint16_t)(used + r_other + (n_other == 0 ? 2 : 0));
        n_other++;
    }
    other_line = n_other > 0;
    if (c->name[0] != '\0' && used + r_text <= avail)
    {
        with_name = true;
        used = (uint16_t)(used + r_text);
    }
    /* The D-STAR message goes before the destination when space is short. */
    if (c->msg[0] != '\0')
    {
        if (used + r_text > avail && with_dest)
        {
            with_dest = false;
            used = (uint16_t)(used - r_text);
        }
        if (used + r_text <= avail)
        {
            with_msg = true;
            used = (uint16_t)(used + r_text);
        }
    }

    if (secs < 0)
        secs = 0;
    if (secs > 5999)
        secs = 5999;
    sniprintf(dur, sizeof(dur), "%u:%02u", (unsigned)(secs / 60),
              (unsigned)(secs % 60));
    dur_w = gfx_getTextWidth(FONT_SIZE_6PT, dur);

    /* Largest callsign font that fits the width and the height left. */
    for (size_t i = 0; i < sizeof(big_fonts) / sizeof(big_fonts[0]); i++)
    {
        fontSize_t f = big_fonts[i];
        uint16_t fh = (uint16_t)(gfx_getFontAscent(f) +
                                 gfx_getFontDescent(f) + 2);
        uint16_t room = (uint16_t)(avail - used + r_big_min);

        if (fh <= room &&
            gfx_getTextWidth(f, c->caller) + dur_w + 6 <= (uint16_t)(x1 - x0))
        {
            big = f;
            break;
        }
    }

    /* Spread what is left between the lines. */
    {
        uint16_t big_h = (uint16_t)(gfx_getFontAscent(big) +
                                    gfx_getFontDescent(big) + 2);
        uint16_t total = (uint16_t)(used - r_big_min + big_h);
        uint16_t lines = (uint16_t)(1 + with_dest + with_name + with_msg +
                                    other_line);
        uint16_t gap = 0;

        if (avail > total)
            gap = (uint16_t)((avail - total) / (lines + (with_chips ? 1 : 0)));
        if (gap > 6)
            gap = 6;
        cursor = (uint16_t)(top + gap / 2);

        /* 1. Callsign and call time */
        {
            uint16_t base = (uint16_t)(cursor + gfx_getFontAscent(big));

            _ui_truncateToWidth(fit, sizeof(fit), big, c->caller,
                                (uint16_t)(x1 - x0 - dur_w - 6));
            gfx_print((point_t){ (int16_t)x0, (int16_t)base }, big,
                      TEXT_ALIGN_LEFT, color_white, "%s", fit);
            gfx_print((point_t){ (int16_t)(x1 - dur_w), (int16_t)base },
                      FONT_SIZE_6PT, TEXT_ALIGN_LEFT, col, "%s", dur);
            cursor = (uint16_t)(cursor + big_h + gap);
        }

        /* 2. Name */
        if (with_name)
        {
            uint16_t base = (uint16_t)(cursor + gfx_getFontAscent(text_fs));

            _ui_truncateToWidth(fit, sizeof(fit), text_fs, c->name,
                                (uint16_t)(x1 - x0));
            gfx_print((point_t){ (int16_t)x0, (int16_t)base }, text_fs,
                      TEXT_ALIGN_LEFT, grey, "%s", fit);
            cursor = (uint16_t)(cursor + r_text + gap);
        }

        /* 3. D-STAR message, light grey */
        if (with_msg)
        {
            uint16_t base = (uint16_t)(cursor + gfx_getFontAscent(text_fs));

            _ui_truncateToWidth(fit, sizeof(fit), text_fs, c->msg,
                                (uint16_t)(x1 - x0));
            gfx_print((point_t){ (int16_t)x0, (int16_t)base }, text_fs,
                      TEXT_ALIGN_LEFT, ui_theme()->text_soft, "%s", fit);
            cursor = (uint16_t)(cursor + r_text + gap);
        }

        /* 4. Destination */
        if (with_dest)
        {
            uint16_t base = (uint16_t)(cursor + gfx_getFontAscent(text_fs));
            uint16_t aw = gfx_getTextWidth(text_fs, "> ");

            gfx_print((point_t){ (int16_t)x0, (int16_t)base }, text_fs,
                      TEXT_ALIGN_LEFT, col, ">");
            _ui_truncateToWidth(fit, sizeof(fit), text_fs, c->dest,
                                (uint16_t)(x1 - x0 - aw - 4));
            if (c->dest_hl)
            {
                /* Not the channel's talkgroup: on a background */
                uint16_t tw = gfx_getTextWidth(text_fs, fit);

                /* Around the glyphs: from the baseline, as the chips */
                uint8_t asc = gfx_getFontAscent(text_fs);
                uint8_t desc = gfx_getFontDescent(text_fs);

                gfx_drawRect((point_t){ (int16_t)(x0 + aw - 2),
                                        (int16_t)(base - asc - 2) },
                             (uint16_t)(tw + 4),
                             (uint16_t)(asc + desc + 4), card_hl, true);
            }
            gfx_print((point_t){ (int16_t)(x0 + aw), (int16_t)base },
                      text_fs, TEXT_ALIGN_LEFT,
                      c->dest_hl ? color_black : color_white, "%s", fit);
            cursor = (uint16_t)(cursor + r_text + gap);
        }

        /* 4b. The other timeslots, under a thin line */
        if (other_line)
        {
            uint16_t ly = (uint16_t)(cursor - gap / 2);

            gfx_drawLine((point_t){ (int16_t)x0, (int16_t)ly },
                         (point_t){ (int16_t)x1, (int16_t)ly },
                         ui_theme()->divider);
            cursor = (uint16_t)(cursor + 2);
            for (uint8_t i = 0; i < n_other; i++)
            {
                uint16_t base = (uint16_t)(cursor +
                                           gfx_getFontAscent(other_fs));

                _ui_truncateToWidth(fit, sizeof(fit), other_fs, c->other[i],
                                    (uint16_t)(x1 - x0));
                gfx_print((point_t){ (int16_t)x0, (int16_t)base }, other_fs,
                          TEXT_ALIGN_LEFT, grey, "%s", fit);
                cursor = (uint16_t)(cursor + r_other);
            }
        }

        /* 5. Mode chips, on the bottom edge */
        if (with_chips)
            _ui_drawChipsRow(x0, x1, (uint16_t)(bot - r_chip + 2), c, col);
    }

    call_drawn_sec = getTick() / 1000;
}

/*
 * Last call heard, one line under the frequency of a single VFO:
 * a mark in the mode colour, the decoder text and its age.
 * @return true when drawn.
 */
static bool _ui_drawLastHeard(uint16_t base)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    long long age_ms = getTick() - lh_end;
    char age[8];
    char fit[24];
    uint16_t aw;
    uint16_t x = 6;
    uint8_t asc = gfx_getFontAscent(fs);

#ifdef CONFIG_DMR_RX
    /* The other timeslot busy: there, in place of the last call */
    if (!call_on)
    {
        char ot[34];

        if (_ui_dmrOtherIdle(ot, sizeof(ot)))
        {
            gfx_drawRect((point_t){ 2, (int16_t)(base - asc + 1) }, 2,
                         (uint16_t)(asc - 1), card_hl, true);
            _ui_truncateToWidth(fit, sizeof(fit), fs, ot,
                                (uint16_t)(CONFIG_SCREEN_WIDTH - x - 4));
            gfx_print((point_t){ (int16_t)x, (int16_t)base }, fs,
                      TEXT_ALIGN_LEFT, card_hl, "%s", fit);
            return true;
        }
    }
#endif
    if (call_on || lh_end == 0 || lh_text[0] == '\0' ||
        age_ms > LAST_HEARD_MAX_MS)
        return false;
    lh_visible = true;

    if (age_ms < 60000)
        sniprintf(age, sizeof(age), "<1m");
    else
        sniprintf(age, sizeof(age), "%um", (unsigned)(age_ms / 60000));
    aw = gfx_getTextWidth(fs, age);

    gfx_drawRect((point_t){ 2, (int16_t)(base - asc + 1) }, 2,
                 (uint16_t)(asc - 1), _ui_modeColour(lh_mode), true);
    _ui_truncateToWidth(fit, sizeof(fit), fs, lh_text,
                        (uint16_t)(CONFIG_SCREEN_WIDTH - x - aw - 8));
    gfx_print((point_t){ (int16_t)x, (int16_t)base }, fs, TEXT_ALIGN_LEFT,
              ui_theme()->text_dim, "%s", fit);
    gfx_print((point_t){ (int16_t)(CONFIG_SCREEN_WIDTH - 3 - aw),
                         (int16_t)base }, fs, TEXT_ALIGN_LEFT,
              ui_theme()->text_dim, "%s", age);
    call_drawn_sec = getTick() / 1000;
    return true;
}

/* Dual-watch colours: PTT side and the side being received. */
static const color_t dw_rx_tint = { 14, 46, 26, 255 };
static const color_t dw_idle_letter = { 170, 170, 175, 255 };
#define DW_STRIPE_W 3

/* First word of a mode line ("NFM", "DMR"...), and what follows it. */
static void _ui_splitModeTag(const char *tag, char *mode, size_t mlen,
                             const char **rest)
{
    size_t i = 0;

    while (tag[i] != '\0' && tag[i] != ' ' && i + 1 < mlen)
    {
        mode[i] = tag[i];
        i++;
    }
    mode[i] = '\0';
    while (tag[i] != '\0' && tag[i] != ' ')
        i++;
    while (tag[i] == ' ')
        i++;
    *rest = tag + i;
}

/*
 * Third line of a compact dual-watch panel: repeater offset and tone in
 * analogue modes, the rest of the mode line otherwise (TS/CC/TG in DMR,
 * RAN in NXDN, DG-ID in C4FM, CAN in M17).
 */
static void _ui_secondaryInfo(char *buf, size_t len, const channel_t *ch,
                              const char *rest)
{
    bool analogue = ch->mode == OPMODE_FM || ch->mode == OPMODE_AM ||
                    ch->mode == OPMODE_USB || ch->mode == OPMODE_LSB;
    int32_t off = (int32_t)ch->tx_frequency - (int32_t)ch->rx_frequency;
    char offs[32] = { 0 };

    if (!analogue)
    {
        sniprintf(buf, len, "%s", rest);
        return;
    }

    if (off != 0)
    {
        uint32_t a = (uint32_t)((off < 0) ? -off : off);
        char sign = (off < 0) ? '-' : '+';
        uint32_t unit = (a < 1000000u) ? 1000u : 1000000u;
        uint32_t whole = a / unit;
        uint32_t frac = (a % unit) / (unit / 1000u);
        char num[24];

        /* "+600 kHz", "-7.6 MHz", "+7.125 kHz" */
        if (frac == 0)
            sniprintf(num, sizeof(num), "%lu", (unsigned long)whole);
        else
        {
            sniprintf(num, sizeof(num), "%lu.%03lu", (unsigned long)whole,
                      (unsigned long)frac);
            stripTrailingZeroes(num);
        }
        sniprintf(offs, sizeof(offs), "%c%s %s", sign, num,
                  (unit == 1000u) ? "kHz" : "MHz");
    }

    if (offs[0] != '\0' && rest[0] != '\0')
        sniprintf(buf, len, "%s  %s", offs, rest);
    else
        sniprintf(buf, len, "%s%s", offs, rest);
}

/*
 * SCAN chip of the scanned side: orange while sweeping, green on a
 * signal, grey while confirming or counting down before going on.
 */
static uint16_t _ui_scanChipText(char *txt, size_t len, color_t *c,
                                 bool receiving)
{
    scanView_t v;

    scan_view(&v);
    *c = ui_theme()->focus;
    if (v.phase == SCAN_HOLD || v.phase == SCAN_CONFIRM)
        *c = receiving ? ui_theme()->rx : ui_theme()->fill_dim;
    if (v.watching)
        *c = ui_theme()->fill_dim;
    if (v.resume_s != 0 && !receiving)
        sniprintf(txt, len, "SCAN %u", (unsigned)v.resume_s);
    else
        sniprintf(txt, len, "SCAN");
    return (uint16_t)(gfx_getTextWidth(FONT_SIZE_6PT, txt) + 10);
}

/*
 * Scan progress: a thin track with a cursor at the entry being scanned
 * (channel of the memory list, or step of the VFO range), so the place
 * in the list shows even when the labels go by too fast to read.
 * Two pixels high from y.
 */
/*
 * Scan progress: a track and a cursor at the scanned entry. thick is
 * for a single watch, which has the room: 3 px track, 5 px cursor;
 * otherwise 1 px and 2 px under a dual-watch panel.
 */
static void _ui_drawScanProgress(uint16_t x, uint16_t y, uint16_t w,
                                 bool thick)
{
    uint16_t th = thick ? 3 : 1;
    uint16_t ch = thick ? 5 : 2;
    scanView_t v;
    uint16_t cw;
    uint16_t cx;

    if (!scan_is_on() || w < 8)
        return;
    scan_view(&v);
    if (v.total < 2)
        return;
    cw = (uint16_t)(w / v.total);
    if (cw < 4)
        cw = 4;
    if (cw > w / 4)
        cw = (uint16_t)(w / 4);
    cx = (uint16_t)(x + (uint32_t)(w - cw) * v.bar / (v.total - 1));
    gfx_drawRect((point_t){ (int16_t)x, (int16_t)(y + 1) }, w, th,
                 ui_theme()->fill_dim, true);
    gfx_drawRect((point_t){ (int16_t)cx, (int16_t)y }, cw, ch,
                 ui_theme()->focus, true);
}

/*
 * True for the dual-watch panel the scan runs on: the side it started
 * on, which keeps it while the focus moves to the other side.
 */
static bool _ui_scanSide(bool is_a)
{
    scanView_t v;

    if (!scan_is_on())
        return false;
    scan_view(&v);
    return v.side_b == !is_a;
}

/* Green RX or red TX chip at the right of a panel's first line. */
static void _ui_drawPanelStatus(uint16_t y, const channel_t *ch,
                                bool focused, bool rx_here, bool ptt,
                                bool scanned)
{
    const uint16_t pad = 4;

    if (scanned && !(ptt && focused))
    {
        char txt[10];
        color_t c;
        uint16_t st_w = _ui_scanChipText(txt, sizeof(txt), &c, rx_here);

        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - st_w),
                     (uint16_t)(y + 1), c, txt);
        return;
    }
    if (ptt && focused && freq_mode_tx_allowed(ch->mode))
    {
        uint16_t st_w = gfx_getTextWidth(FONT_SIZE_6PT, "TX") + 10;
        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - st_w),
                     (uint16_t)(y + 1), ui_theme()->tx, "TX");
    }
    else if (!ptt && rx_here)
    {
        uint16_t st_w = gfx_getTextWidth(FONT_SIZE_6PT, "RX") + 10;
        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - st_w),
                     (uint16_t)(y + 1), ui_theme()->rx, "RX");
    }
}

/*
 * Compact dual-watch panel, three lines:
 *   letter, mode and name (channel number and label, or VFO);
 *   the frequency, as large as fits;
 *   offset and tone, or the digital settings.
 */
static void _ui_drawVfoPanelCompact(uint16_t y, uint16_t h,
                                    const channel_t *ch, bool is_a,
                                    bool focused, bool rx_here, bool ptt,
                                    bool mem, uint16_t index,
                                    const ui_state_t *ui)
{
    const fontSize_t fs = FONT_SIZE_6PT;
    const uint16_t x0 = DW_STRIPE_W + 3;
    uint8_t asc = gfx_getFontAscent(fs);
    uint8_t desc = gfx_getFontDescent(fs);
    uint16_t line_h = (uint16_t)(asc + desc + 2);
    uint16_t base1 = (uint16_t)(y + 1 + asc);
    char mode_tag[24];
    char mode[8];
    const char *rest;
    char info[32];
    char name[CPS_STR_SIZE + 12];
    char fit[CPS_STR_SIZE + 12];
    uint16_t x = x0;
    uint16_t right = CONFIG_SCREEN_WIDTH - 4;
    bool with_info;
    ch_display_t disp;
    bool label_big;
    bool label_only = false;
    bool dw = ch == &last_state.dw_channel;
    unsigned number = _ui_memNumber(dw, index);
    char bank[BANK_TAG_LEN];

    bool quiet = _ui_scanQuiet(_ui_scanSide(is_a));

    /* The bank goes on the last line, or after the number without one. */
    bank[0] = '\0';
    if (mem && !quiet)
        _ui_bankTag(bank, sizeof(bank), dw);
    bool bank_low = bank[0] != '\0' && h >= (uint16_t)(3 * line_h + 16);
    const char *bank_top = bank_low ? "" : bank;

    _ui_modeTag(mode_tag, sizeof(mode_tag), ch, focused, ui);
    _ui_splitModeTag(mode_tag, mode, sizeof(mode), &rest);
    _ui_secondaryInfo(info, sizeof(info), ch, rest);
#ifdef CONFIG_TETRA
    /* The side listened to: what its TETRA receiver hears */
    {
        char live[32];

        _ui_tetraLiveText(live, sizeof(live), ch,
                          is_a ? !last_state.dw_side_b
                               : last_state.dw_side_b, is_a);
        if (live[0] != '\0')
            sniprintf(info, sizeof(info), "%s", live);
    }
#endif
    /*
     * Ch Display: the name sits next to the number with Lbl+fre(+n),
     * replaces the frequency with Label / Lbl+num / Number, and is
     * left out with Freq. While sweeping, only Scanning is shown.
     */
    disp = last_state.settings.ch_display;
    /*
     * Label / Number / Lbl+num fill the info band. Lbl+fre(+n) keep
     * number and label on this line; the info band is the frequency.
     */
    label_big = mem && !quiet &&
                (disp == CH_DISPLAY_LABEL || disp == CH_DISPLAY_NUM ||
                 disp == CH_DISPLAY_LABEL_NUM);
    if (quiet)
        name[0] = '\0';
    else if (mem && ch->name[0] != '\0' &&
             (disp == CH_DISPLAY_LABEL_FREQ ||
              disp == CH_DISPLAY_LABEL_FREQ_NUM))
    {
        /*
         * Lbl+fre(+n): number and a small frequency on this line, the
         * label large in the band (it shrinks, then scrolls).
         */
        char body[16];
        char extra[4];

        _ui_mhzParts(ptt && focused ? ch->tx_frequency : ch->rx_frequency,
                     body, sizeof(body), extra, sizeof(extra));
        sniprintf(name, sizeof(name), "%u%s  %s%s", number, bank_top, body,
                  extra);
        label_big = true;
        label_only = true;
    }
    else if (mem && disp == CH_DISPLAY_FREQ)
        sniprintf(name, sizeof(name), "%u%s", number, bank_top);
    else if (mem)
        sniprintf(name, sizeof(name), "%s",
                  (bank_top[0] != '\0') ? bank_top + 1 : "");
    else
        sniprintf(name, sizeof(name), "VFO");

    /* Line 1: letter, mode, name; RX/TX chip on the right. */
    gfx_print((point_t){ (int16_t)x, (int16_t)base1 }, fs, TEXT_ALIGN_LEFT,
              focused ? color_orange : dw_idle_letter, "%s",
              is_a ? "A" : "B");
    x = (uint16_t)(x + gfx_getTextWidth(fs, is_a ? "A" : "B") + 5);
    if (!quiet)
    {
        gfx_print((point_t){ (int16_t)x, (int16_t)base1 }, fs,
                  TEXT_ALIGN_LEFT,
                  ui_modeColour(ch->mode),
                  "%s", mode);
        x = (uint16_t)(x + gfx_getTextWidth(fs, mode) + 5);
    }
    if (_ui_scanSide(is_a) && !(ptt && focused))
    {
        char txt[10];
        color_t c;

        right = (uint16_t)(right - _ui_scanChipText(txt, sizeof(txt), &c,
                                                    rx_here) - 4);
    }
    else if ((ptt && focused) || (!ptt && rx_here))
        right = (uint16_t)(right - gfx_getTextWidth(fs, "RX") - 14);
    if (!quiet && name[0] != '\0' && right > x)
    {
        _ui_truncateToWidth(fit, sizeof(fit), fs, name,
                            (uint16_t)(right - x));
        gfx_print((point_t){ (int16_t)x, (int16_t)base1 }, fs,
                  TEXT_ALIGN_LEFT, yellow_fab413, "%s", fit);
    }
    _ui_drawPanelStatus(y, ch, focused, rx_here, ptt, _ui_scanSide(is_a));

    /* Line 3 only when the frequency keeps a readable size. */
    with_info = !quiet && (info[0] != '\0' || bank_low) &&
                h >= (uint16_t)(3 * line_h + 16);
    if (with_info)
    {
        uint16_t base3 = (uint16_t)(y + h - desc - 2);
        uint16_t room = (uint16_t)(CONFIG_SCREEN_WIDTH - x0 - 4);

        /* On the right, the bank's name, or Bk3 when it has no room */
        if (bank_low)
        {
            const char *text = bank + 1;
            uint16_t used = gfx_getTextWidth(fs, info);
            uint16_t bw;
            bankHdr_t hdr;

            if (mem_bankHeader(&hdr, dw ? last_state.dw_bank
                                        : last_state.bank) != -1 &&
                hdr.name[0] != '\0' &&
                used + 6 + gfx_getTextWidth(fs, hdr.name) <= room)
                text = hdr.name;
            bw = gfx_getTextWidth(fs, text);
            gfx_print((point_t){ (int16_t)(x0 + room - bw),
                                 (int16_t)base3 }, fs, TEXT_ALIGN_LEFT,
                      yellow_fab413, "%s", text);
            room = (uint16_t)(room - bw - 6);
        }
        _ui_truncateToWidth(fit, sizeof(fit), fs, info, room);
        gfx_print((point_t){ (int16_t)x0, (int16_t)base3 }, fs,
                  TEXT_ALIGN_LEFT, dw_idle_letter, "%s", fit);
    }

    /* Line 2: the frequency fills what is left. */
    {
        uint16_t fy = (uint16_t)(y + line_h);
        uint16_t fb = (uint16_t)(y + h - (with_info ? line_h : 1));
        uint16_t fh = (fb > fy) ? (uint16_t)(fb - fy) : 0;

        info_scan = _ui_scanSide(is_a);
        info_label_only = label_only;
        _ui_drawChannelInfo(fy, fh, ch, label_big, index, ptt && focused);
        info_label_only = false;
        info_scan = false;
    }
}

/**
 * One dual-watch panel. The panel holding the PTT has an orange bar on
 * its left and an orange side mark; the panel being received has a
 * green-tinted background and the RX chip.
 */
static void _ui_drawVfoPanel(uint16_t y, uint16_t h, const channel_t *ch,
                             bool is_a, bool focused, bool rx_here, bool ptt,
                             bool mem, uint16_t index,
                             const ui_state_t *ui)
{
    const uint16_t pad = 4;
    color_t side_col = focused ? color_orange : dw_idle_letter;

    if (!ptt && rx_here)
        gfx_drawRect((point_t){ 0, y }, CONFIG_SCREEN_WIDTH, h, dw_rx_tint,
                     true);
    if (focused)
        gfx_drawRect((point_t){ 0, y }, DW_STRIPE_W, h, color_orange, true);

    if (_ui_headerCompact())
    {
        _ui_drawVfoPanelCompact(y, h, ch, is_a, focused, rx_here, ptt, mem,
                                index, ui);
        if (_ui_scanSide(is_a))
            _ui_drawScanProgress(DW_STRIPE_W + 3, (uint16_t)(y + h - 2),
                                 (uint16_t)(CONFIG_SCREEN_WIDTH -
                                            DW_STRIPE_W - 7), false);
        return;
    }

    /*
     * Keep a strip for the side letter and the mode so the frequency
     * block does not cover FM / M17 / T. While sweeping, leave the
     * strip empty: only Scanning is drawn below.
     */
    {
        bool quiet = _ui_scanQuiet(_ui_scanSide(is_a));
        uint8_t tag_h = quiet ? 0
                              : (uint8_t)(gfx_getFontAscent(FONT_SIZE_6PT) +
                                          1);
        uint16_t info_y = (uint16_t)(y + tag_h);
        uint16_t info_h = (h > tag_h) ? (uint16_t)(h - tag_h) : 0;
        info_scan = _ui_scanSide(is_a);
        _ui_drawChannelInfo(info_y, info_h, ch, mem, index, ptt && focused);
        info_scan = false;
    }

    /* Side, mode, and RX/TX. Hidden while the scan is sweeping. */
    if (!_ui_scanQuiet(_ui_scanSide(is_a)))
    {
        char mode_tag[36];
        char mark[SIDE_MARK_LEN];
        uint16_t by = (uint16_t)(y + gfx_getFontAscent(FONT_SIZE_6PT));
        uint16_t side_w;
        uint16_t tag_x;

        _ui_modeTag(mode_tag, sizeof(mode_tag), ch, focused, ui);
#ifdef CONFIG_TETRA
        {
            char live[28];

            _ui_tetraLiveText(live, sizeof(live), ch,
                              is_a ? !last_state.dw_side_b
                                   : last_state.dw_side_b, is_a);
            if (live[0] != '\0')
                sniprintf(mode_tag, sizeof(mode_tag), "T %s", live);
        }
#endif
        _ui_sideMark(mark, sizeof(mark), mem, index, is_a ? 0 : 1);
        gfx_print((point_t){ pad, by }, FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
                  side_col, "%s", mark);
        side_w = gfx_getTextWidth(FONT_SIZE_6PT, mark);
        tag_x = (uint16_t)(pad + side_w + 4);
        {
            char fit[36];

            _ui_truncateToWidth(fit, sizeof(fit), FONT_SIZE_6PT, mode_tag,
                                (CONFIG_SCREEN_WIDTH > tag_x + 2)
                                    ? (uint16_t)(CONFIG_SCREEN_WIDTH -
                                                 tag_x - 2)
                                    : 0);
            gfx_print((point_t){ tag_x, by }, FONT_SIZE_6PT,
                      TEXT_ALIGN_LEFT, ui_modeColour(ch->mode), "%s", fit);
        }
#ifdef CONFIG_TETRA
        if (ch->mode == OPMODE_TETRA)
        {
            char net[16];
            bool live = is_a ? !last_state.dw_side_b
                             : last_state.dw_side_b;
            uint16_t nx;

            _ui_tetraNetText(net, sizeof(net), live);
            nx = gfx_getTextWidth(FONT_SIZE_6PT, mode_tag);
            nx = (uint16_t)(pad + side_w + 4 + nx + 4);
            {
                char fit[16];
                uint16_t room = (CONFIG_SCREEN_WIDTH > nx + 2)
                                    ? (uint16_t)(CONFIG_SCREEN_WIDTH - nx - 2)
                                    : 0;
                _ui_truncateToWidth(fit, sizeof(fit), FONT_SIZE_6PT,
                                    net, room);
                gfx_print((point_t){ nx, by }, FONT_SIZE_6PT,
                          TEXT_ALIGN_LEFT, color_white, "%s", fit);
            }
        }
#endif
    }

    _ui_drawPanelStatus(y, ch, focused, rx_here, ptt, _ui_scanSide(is_a));
    if (_ui_scanSide(is_a))
        _ui_drawScanProgress(DW_STRIPE_W + 3, (uint16_t)(y + h - 2),
                             (uint16_t)(CONFIG_SCREEN_WIDTH - DW_STRIPE_W -
                                        7), false);
}

/**
 * Dual-watch: two stacked panels with a blue divider (mockup).
 */
static void _ui_drawDualWatch(const ui_state_t *ui, const callCard_t *card)
{
    const channel_t *ch_a;
    const channel_t *ch_b;
    bool mem_a;
    bool mem_b;
    uint16_t idx_a;
    uint16_t idx_b;
    bool ptt = platform_getPttStatus();
    bool receiving = !ptt && dual_watch_rx_active();
    uint16_t top = (uint16_t)(_ui_mainAreaTop() + 1);
    uint16_t bottom = _ui_mainAreaBottom();
    uint16_t usable = (bottom > top + 1) ? (uint16_t)(bottom - top - 1) : 0;
    uint16_t panel_h = usable / 2;
    uint16_t mid_y = (uint16_t)(top + panel_h);

    if (last_state.dw_side_b)
    {
        ch_b = &last_state.channel;
        ch_a = &last_state.dw_channel;
        mem_b = last_state.channel_is_mem;
        mem_a = last_state.dw_is_mem;
        idx_b = last_state.channel_index;
        idx_a = last_state.dw_channel_index;
    }
    else
    {
        ch_a = &last_state.channel;
        ch_b = &last_state.dw_channel;
        mem_a = last_state.channel_is_mem;
        mem_b = last_state.dw_is_mem;
        idx_a = last_state.channel_index;
        idx_b = last_state.dw_channel_index;
    }

    /*
     * The wash stays on the edited VFO. RX follows the side the radio
     * is actually listening to.
     */
    bool focus_a = !last_state.dw_focus_b;
    bool focus_b = last_state.dw_focus_b;
    bool rx_a = receiving && !last_state.dw_side_b;
    bool rx_b = receiving && last_state.dw_side_b;

    /* A call is received on the side the receiver is on. */
    if (card != NULL && !last_state.dw_side_b)
        _ui_drawCallCard(0, top, CONFIG_SCREEN_WIDTH, panel_h, card);
    else
        _ui_drawVfoPanel(top, panel_h, ch_a, true, focus_a,
                         rx_a, ptt, mem_a, idx_a, ui);
    gfx_drawHLine(mid_y, 1, ui_theme()->dw_divider);
    if (card != NULL && last_state.dw_side_b)
        _ui_drawCallCard(0, (uint16_t)(mid_y + 1), CONFIG_SCREEN_WIDTH,
                         panel_h, card);
    else
        _ui_drawVfoPanel((uint16_t)(mid_y + 1), panel_h, ch_b, false,
                         focus_b, rx_b, ptt, mem_b, idx_b, ui);
}

/**
 * Single VFO / MEM body: chips + name + large MHz (mockup).
 */
static void _ui_drawSingleVfoBody(bool mem_mode, const ui_state_t *ui)
{
    _ui_callTrack(NULL);

    const channel_t *ch = &last_state.channel;
    const uint16_t pad = 4;
    uint16_t y = (uint16_t)(_ui_mainAreaTop() + 3);
    char mode_tag[20] = { 0 };
    char mark[SIDE_MARK_LEN];
    bool ptt = platform_getPttStatus();
    bool receiving = !ptt && dual_watch_rx_active();
    uint16_t x = pad;

    bool quiet = _ui_scanQuiet(true);

    _ui_modeTag(mode_tag, sizeof(mode_tag), ch, true, ui);
    _ui_sideMark(mark, sizeof(mark), mem_mode, last_state.channel_index, -1);

    if (!quiet)
    {
        if (mem_mode)
            x = (uint16_t)(pad + _ui_drawChip(pad, y, ui_theme()->mark_mem,
                                              mark) + 4);
        else
            x = (uint16_t)(pad + _ui_drawChip(pad, y, ui_theme()->mark_vfo,
                                              mark) + 4);
        x = (uint16_t)(x + _ui_drawModeChip(x, y, ch->mode, mode_tag) + 4);
#ifdef CONFIG_TETRA
        if (ch->mode == OPMODE_TETRA)
        {
            char net[16];
            uint8_t fh = gfx_getFontHeight(FONT_SIZE_6PT);

            _ui_tetraNetText(net, sizeof(net), true);
            gfx_print((point_t){ x, (uint16_t)(y + 2 + fh) }, FONT_SIZE_6PT,
                      TEXT_ALIGN_LEFT, color_white, "%s", net);
        }
#endif
    }

    /* RX / TX only — never STBY when idle. No TX chip on RX-only modes. */
    if (ptt && freq_mode_tx_allowed(ch->mode))
    {
        uint16_t sw = gfx_getTextWidth(FONT_SIZE_6PT, "TX") + 10;
        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - sw), y,
                     ui_theme()->tx, "TX");
    }
    else if (scan_is_on())
    {
        char txt[10];
        color_t c;
        uint16_t sw = _ui_scanChipText(txt, sizeof(txt), &c, receiving);

        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - sw), y, c, txt);
    }
    else if (receiving)
    {
        uint16_t sw = gfx_getTextWidth(FONT_SIZE_6PT, "RX") + 10;
        _ui_drawChip((uint16_t)(CONFIG_SCREEN_WIDTH - pad - sw), y,
                     ui_theme()->rx, "RX");
    }
    /*
     * Everything under the status chips is for the channel text.
     * Label takes the largest font, then frequency, then the number.
     */
    {
        uint16_t info_y = (uint16_t)(y + (quiet ? 4 : 16));
        uint16_t info_bot = _ui_mainAreaBottom();
        uint16_t info_h = (info_bot > info_y) ? (uint16_t)(info_bot - info_y)
                                              : 0;
        uint16_t lh_h = (uint16_t)(gfx_getFontAscent(FONT_SIZE_6PT) +
                                   gfx_getFontDescent(FONT_SIZE_6PT) + 3);

        /* Last call heard under the frequency, while there is room. */
        if (!quiet && info_h >= (uint16_t)(lh_h + 44) &&
            _ui_drawLastHeard((uint16_t)(info_bot - 2 -
                              gfx_getFontDescent(FONT_SIZE_6PT))))
            info_h = (uint16_t)(info_h - lh_h);
        /*
         * Scan progress under the channel text (and above the last
         * call): at the top it covered the SCAN chip and "Scanning".
         */
        if (scan_is_on() && info_h >= 30)
        {
            info_h = (uint16_t)(info_h - 9);
            _ui_drawScanProgress(pad, (uint16_t)(info_y + info_h + 2),
                                 (uint16_t)(CONFIG_SCREEN_WIDTH - 2 * pad),
                                 true);
        }
        info_scan = scan_is_on();
        _ui_drawChannelInfo(info_y, info_h, ch, mem_mode,
                            last_state.channel_index, ptt);
        info_scan = false;
    }
}

#ifdef CONFIG_TETRA
/* Same chip as the other modes: "VFO A/B" or the channel number. */
static void _ui_drawTetraMark(bool mem_mode)
{
    char mark[SIDE_MARK_LEN];

    uint16_t x = layout.horizontal_pad;
    uint16_t y = (uint16_t)(layout.top_h + 1);
    const channel_t *ch = &last_state.channel;

    _ui_sideMark(mark, sizeof(mark), mem_mode, last_state.channel_index, -1);
    x = (uint16_t)(x + _ui_drawChip(x, y,
                                    mem_mode ? ui_theme()->mark_mem
                                             : ui_theme()->mark_vfo,
                                    mark) + 4);

    /* The channel label next to the chip, as Ch Display asks. */
    if (mem_mode && ch->name[0] != '\0' &&
        (last_state.settings.ch_display == CH_DISPLAY_LABEL ||
         last_state.settings.ch_display == CH_DISPLAY_LABEL_FREQ ||
         last_state.settings.ch_display == CH_DISPLAY_LABEL_NUM ||
         last_state.settings.ch_display == CH_DISPLAY_LABEL_FREQ_NUM) &&
        x + 8 < CONFIG_SCREEN_WIDTH)
    {
        const fontSize_t fs = FONT_SIZE_8PT;
        char fit[CPS_STR_SIZE];

        _ui_truncateToWidth(fit, sizeof(fit), fs, ch->name,
                            (uint16_t)(CONFIG_SCREEN_WIDTH - x - 2));
        gfx_print((point_t){ (int16_t)x,
                             (int16_t)(y + 1 + gfx_getFontAscent(fs)) },
                  fs, TEXT_ALIGN_LEFT, color_white, "%s", fit);
    }
}
#endif

/*
 * A digital call: the caller card where one fits, else the call screen
 * of the mode (M17, TETRA). The card covers the area between the header
 * and the bottom, or, with the compact header in dual watch, the panel
 * of the side being received.
 */
static void _ui_drawCall(ui_state_t *ui_state)
{
    callCard_t card;
    uint16_t top = (uint16_t)(_ui_mainAreaTop() + 1);
    uint16_t bot = _ui_mainAreaBottom();

    if (!_ui_callCard(&card))
    {
        _ui_callTrack(NULL);
        _ui_drawModeInfo(ui_state);
        return;
    }
    _ui_callTrack(&card);

    /*
     * Dual watch: the call holds the receiver, so it takes the whole
     * screen as in single watch; the first chip says which VFO it is
     * on. The two panels come back at the end of the call.
     */
    if (last_state.settings.dual_watch)
    {
        uint8_t n = (card.nchips < CALL_CHIPS) ? card.nchips
                                               : (uint8_t)(CALL_CHIPS - 1);

        memmove(card.chips[1], card.chips[0], n * sizeof(card.chips[0]));
        card.chip_hl = (uint8_t)(card.chip_hl << 1);
        sniprintf(card.chips[0], sizeof(card.chips[0]), "VFO %c",
                  last_state.dw_side_b ? 'B' : 'A');
        card.nchips = (uint8_t)(n + 1);
    }
    if (bot > top + 2)
        _ui_drawCallCard(0, top, CONFIG_SCREEN_WIDTH,
                         (uint16_t)(bot - top - 1), &card);
}

void _ui_drawMainVFO(ui_state_t* ui_state)
{
    gfx_clearScreen();
    lh_visible = false;
    _ui_drawMainTop(ui_state);

    if (_ui_callShown())
    {
        _ui_drawCall(ui_state);
    }
    else if (last_state.settings.dual_watch)
    {
        _ui_callTrack(NULL);
        _ui_drawDualWatch(ui_state, NULL);
    }
#ifdef CONFIG_TETRA
    else if (last_state.channel.mode == OPMODE_TETRA)
    {
        /* Cell MCC/MNC on the original lines, then the frequency. */
        _ui_drawTetraMark(false);
        _ui_drawModeInfo(ui_state);
        _ui_drawFrequency();
        _ui_drawTetraLine1(ui_state);
    }
#endif
    else
    {
        _ui_drawSingleVfoBody(false, ui_state);
    }

    /* The compact header carries the S-meter. */
    if (!_ui_headerCompact())
        _ui_drawMainBottom();
}

void _ui_drawMainVFOInput(ui_state_t* ui_state)
{
    gfx_clearScreen();
    _ui_drawMainTop(ui_state);
    _ui_drawVFOMiddleInput(ui_state);
    /* The compact header carries the S-meter. */
    if (!_ui_headerCompact())
        _ui_drawMainBottom();
}

void _ui_drawMainMEM(ui_state_t* ui_state)
{
    gfx_clearScreen();
    lh_visible = false;
    _ui_drawMainTop(ui_state);

    if (_ui_callShown())
    {
        _ui_drawCall(ui_state);
    }
    else if (last_state.settings.dual_watch)
    {
        _ui_callTrack(NULL);
        _ui_drawDualWatch(ui_state, NULL);
    }
#ifdef CONFIG_TETRA
    else if (last_state.channel.mode == OPMODE_TETRA)
    {
        _ui_drawTetraMark(true);
        _ui_drawModeInfo(ui_state);
        _ui_drawFrequency();
        _ui_drawTetraLine1(ui_state);
    }
#endif
    else
    {
        _ui_drawSingleVfoBody(true, ui_state);
    }

    /* The compact header carries the S-meter. */
    if (!_ui_headerCompact())
        _ui_drawMainBottom();
}

static uint16_t _ui_rssi_px(int16_t dbm, uint16_t height, int16_t floor,
                           int16_t range)
{
    if (range <= 0)
        range = 1;
    if (dbm < floor)
        dbm = floor;
    if (dbm > floor + range)
        dbm = (int16_t)(floor + range);
    return (uint16_t)(((int32_t)dbm - floor) * height / range);
}

/*
 * Bottom of the scale. The full 80 dB range starts at the S-meter
 * floor. A smaller range starts just under the quietest column heard,
 * on a 5 dB grid, so the noise stays at the bottom and the signals
 * fill the height.
 */
static int16_t _ui_spectrumFloor(const int16_t *live, uint8_t n,
                                 int16_t range)
{
    int16_t low = 0;
    bool any = false;

    if (range >= SPECTRUM_CEIL_DBM - SPECTRUM_FLOOR_DBM)
        return SPECTRUM_FLOOR_DBM;
    for (uint8_t i = 0; i < n; i++)
    {
        if (live[i] <= SPECTRUM_FLOOR_DBM)
            continue;
        if (!any || live[i] < low)
            low = live[i];
        any = true;
    }
    if (!any)
        return SPECTRUM_FLOOR_DBM;
    low = (int16_t)(low - 2);
    if (low < SPECTRUM_FLOOR_DBM)
        return SPECTRUM_FLOOR_DBM;
    return (int16_t)(low - (((low % 5) + 5) % 5));
}

static void _ui_format_step(char *buf, size_t len, freq_t step)
{
    unsigned long khz = step / 1000u;
    unsigned long frac = step % 1000u;

    if (frac == 0)
        sniprintf(buf, len, "%lu kHz", khz);
    else if ((frac % 100u) == 0)
        sniprintf(buf, len, "%lu.%lu kHz", khz, frac / 100u);
    else
        sniprintf(buf, len, "%lu.%02lu kHz", khz, frac / 10u);
}

/*
 * Memory channels seen by the VFO analyser: the name of the centre when
 * it is a channel frequency, and the columns that hold a channel. Worked
 * out again only when the centre, the step or the columns change.
 */
static struct
{
    bool valid;
    freq_t center;
    freq_t step;
    uint8_t n;
    char name[CPS_STR_SIZE];
    uint8_t marks[(SPECTRUM_BINS_MAX + 7) / 8];
}
spec_names;

/* The channel list changed (spectrum opened): look again. */
void _ui_spectrumNamesReset(void)
{
    spec_names.valid = false;
}

/* A channel within 50 Hz of the centre names it. */
#define SPEC_NAME_TOL_HZ 50

static void _ui_spectrumNames(freq_t center, freq_t step, uint8_t n)
{
    freq_t lo;
    bool named = false;

    if (spec_names.valid && spec_names.center == center &&
        spec_names.step == step && spec_names.n == n)
        return;
    spec_names.valid = true;
    spec_names.center = center;
    spec_names.step = step;
    spec_names.n = n;
    spec_names.name[0] = '\0';
    memset(spec_names.marks, 0, sizeof(spec_names.marks));
    if (step == 0 || n == 0 || n > SPECTRUM_BINS_MAX)
        return;

    lo = spectrum_bin_freq(center, step, n, 0);
    for (uint16_t k = 0; k < mem_list.count; k++)
    {
        freq_t f = mem_list.freq[k];
        int64_t d = (int64_t)f - (int64_t)center;
        int64_t col;

        if (!named && d >= -SPEC_NAME_TOL_HZ && d <= SPEC_NAME_TOL_HZ)
        {
            channel_t ch;

            if (mem_list_read(&mem_list, k, &ch) == 0)
            {
                if (ch.name[0] != '\0')
                    sniprintf(spec_names.name, sizeof(spec_names.name),
                              "%s", ch.name);
                else
                    sniprintf(spec_names.name, sizeof(spec_names.name),
                              "CH%u", (unsigned)(mem_list.sel[k] + 1));
                named = true;
            }
        }

        /* Column whose half-step either side holds the channel. */
        d = (int64_t)f - (int64_t)lo + (int64_t)(step / 2);
        if (d < 0)
            continue;
        col = d / (int64_t)step;
        if (col >= n)
            continue;
        spec_names.marks[col / 8] |= (uint8_t)(1u << (col % 8));
    }
}

static bool _ui_spectrumMarked(uint8_t col)
{
    return (spec_names.marks[col / 8] & (1u << (col % 8))) != 0;
}

/* Integer square root, for the compressed scales. */
static uint32_t _ui_isqrt(uint32_t v)
{
    uint32_t r = 0;
    uint32_t bit = 1u << 30;

    while (bit > v)
        bit >>= 2;
    while (bit != 0)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else
            r >>= 1;
        bit >>= 2;
    }
    return r;
}

/*
 * Bar height on a square-root scale of the dB above the floor: weak
 * signals stand out, strong ones no longer fill the height. Used when the
 * waterfall leaves the bars little room.
 */
static uint16_t _ui_rssi_px_sqrt(int16_t dbm, uint16_t height, int16_t floor,
                                 int16_t range)
{
    uint32_t frac;

    if (range <= 0)
        range = 1;
    if (dbm <= floor)
        return 0;
    if (dbm > floor + range)
        dbm = (int16_t)(floor + range);
    frac = (uint32_t)(dbm - floor) * 65535u / (uint32_t)range;
    return (uint16_t)(_ui_isqrt(frac) * height / 256u);
}

/*
 * Waterfall scale, in dBm: fixed, so a colour is a signal strength
 * whatever the bars show. The receiver noise sits just above the bottom.
 */
#define WF_LOW_DBM  (-130)
#define WF_HIGH_DBM (-60)

/* Waterfall level 0-255 of a stored cell, square-root of the dB. */
static uint8_t _ui_wfLevel(uint8_t cell)
{
    int32_t db = (int32_t)cell + SPECTRUM_FLOOR_DBM - WF_LOW_DBM;
    uint32_t t;

    if (db <= 0)
        return 0;
    if (db >= WF_HIGH_DBM - WF_LOW_DBM)
        return 255;
    t = _ui_isqrt((uint32_t)db * 65535u / (WF_HIGH_DBM - WF_LOW_DBM));
    return (uint8_t)(t > 255 ? 255 : t);
}

/*
 * Waterfall colour of a level, 0 (bottom of the scale) to 255 (top):
 * black, blue, cyan, yellow, red.
 */
static color_t _ui_wfColour(uint8_t t)
{
    static const uint8_t stops[5][3] =
    {
        {   0,   0,   0 },
        {   0,  30, 200 },
        {   0, 200, 230 },
        { 250, 220,   0 },
        { 255,  40,   0 },
    };
    uint8_t seg = (uint8_t)(t / 64);
    uint16_t frac = (uint16_t)(t % 64);
    color_t c;

    if (seg >= 4)
    {
        seg = 3;
        frac = 64;
    }
    else if (t == 255)
        frac = 64;
    c.r = (uint8_t)(stops[seg][0] +
                    ((int)stops[seg + 1][0] - stops[seg][0]) * frac / 64);
    c.g = (uint8_t)(stops[seg][1] +
                    ((int)stops[seg + 1][1] - stops[seg][1]) * frac / 64);
    c.b = (uint8_t)(stops[seg][2] +
                    ((int)stops[seg + 1][2] - stops[seg][2]) * frac / 64);
    c.alpha = 255;
    return c;
}

/* A frequency as the spectrum prints it. */
static void _ui_spectrumFreqText(char *buf, size_t len, freq_t f)
{
    sniprintf(buf, len, "%lu.%04lu", (unsigned long)(f / 1000000u),
              (unsigned long)((f % 1000000u) / 100u));
}

/* Name in yellow on the left, the MHz in small print on the right. */
static void _ui_spectrumNamedTop(const char *name, freq_t center)
{
    const fontSize_t fs = FONT_SIZE_8PT;
    char mhz[16];
    char fit[CPS_STR_SIZE];
    uint16_t mw;
    uint16_t room;

    _ui_spectrumFreqText(mhz, sizeof(mhz), center);
    mw = gfx_getTextWidth(FONT_SIZE_6PT, mhz);
    room = (CONFIG_SCREEN_WIDTH > mw + 10)
               ? (uint16_t)(CONFIG_SCREEN_WIDTH - mw - 10)
               : 0;
    _ui_truncateToWidth(fit, sizeof(fit), fs, name, room);
    gfx_print((point_t){ 2, layout.line1_pos.y }, fs, TEXT_ALIGN_LEFT,
              yellow_fab413, "%s", fit);
    gfx_print((point_t){ (int16_t)(CONFIG_SCREEN_WIDTH - 2 - mw),
                         layout.line1_pos.y }, FONT_SIZE_6PT,
              TEXT_ALIGN_LEFT, color_white, "%s", mhz);
}

/*
 * Fade of the bars: a column follows a stronger level at once and sinks
 * back slowly, SPEC_FADE_DB_PER_S, so a channel with traffic keeps
 * glowing between its words while the noise stays down. Display only:
 * the sweep, the peaks and the waterfall are not changed.
 */
#define SPEC_FADE_DB_PER_S 12

static int16_t spec_fade[SPECTRUM_BINS_MAX];
static long long spec_fade_tick;
static freq_t spec_fade_center;
static freq_t spec_fade_step;
static uint8_t spec_fade_n;
static uint32_t spec_fade_starts;

static void _ui_spectrumFade(const int16_t *live, uint8_t n)
{
    long long now = getTick();
    freq_t center = spectrum_get_center();
    freq_t step = spectrum_get_step();
    uint32_t starts = spectrum_starts();
    bool reset = n != spec_fade_n || center != spec_fade_center ||
                 step != spec_fade_step || starts != spec_fade_starts;
    long long dt = now - spec_fade_tick;
    int64_t moved = (int64_t)center - (int64_t)spec_fade_center;
    int32_t cols = 0;
    int16_t drop;

    /* A new centre moves the columns, the glow goes with them. */
    if (reset && n == spec_fade_n && step == spec_fade_step && step != 0 &&
        starts == spec_fade_starts && !spectrum_is_list() &&
        freq_step_count(step, moved, &cols) && cols < (int32_t)n &&
        cols > -(int32_t)n)
    {
        spectrum_slide(spec_fade, n, (int)cols, SPECTRUM_FLOOR_DBM);
        reset = false;
    }

    if (dt < 0 || dt > 2000)
        dt = 0;
    /* Whole dB only: the rest waits for the next frame. */
    drop = (int16_t)(dt * SPEC_FADE_DB_PER_S / 1000);
    if (drop > 0 || reset)
        spec_fade_tick = now;
    for (uint8_t i = 0; i < n; i++)
    {
        if (reset || live[i] >= spec_fade[i] - drop)
            spec_fade[i] = live[i];
        else
            spec_fade[i] = (int16_t)(spec_fade[i] - drop);
    }
    spec_fade_n = n;
    spec_fade_center = center;
    spec_fade_step = step;
    spec_fade_starts = starts;
}

/* Noise level of the sweep: the median of the columns, 1 dB buckets. */
static int16_t _ui_spectrumNoise(const int16_t *live, uint8_t n)
{
    static uint8_t hist[SPECTRUM_CEIL_DBM - SPECTRUM_FLOOR_DBM + 1];
    uint16_t seen = 0;

    memset(hist, 0, sizeof(hist));
    for (uint8_t i = 0; i < n; i++)
    {
        int v = live[i];

        if (v < SPECTRUM_FLOOR_DBM)
            v = SPECTRUM_FLOOR_DBM;
        if (v > SPECTRUM_CEIL_DBM)
            v = SPECTRUM_CEIL_DBM;
        if (hist[v - SPECTRUM_FLOOR_DBM] < 255)
            hist[v - SPECTRUM_FLOOR_DBM]++;
    }
    for (uint16_t b = 0; b < sizeof(hist); b++)
    {
        seen += hist[b];
        if (seen * 2 >= n)
            return (int16_t)(SPECTRUM_FLOOR_DBM + b);
    }
    return SPECTRUM_FLOOR_DBM;
}

/*
 * Colour of a column by its level above the noise, in the waterfall
 * colours. Up to SPEC_COLD_DB above the noise it stays plain blue, so
 * the noise is quiet; then cyan, yellow, red at SPEC_RED_DB and more.
 */
#define SPEC_COLD_DB 6
#define SPEC_RED_DB  30

static color_t _ui_spectrumBarColour(int16_t dbm, int16_t noise)
{
    int d = dbm - noise - SPEC_COLD_DB;

    if (d < 0)
        d = 0;
    if (d > SPEC_RED_DB - SPEC_COLD_DB)
        d = SPEC_RED_DB - SPEC_COLD_DB;
    return _ui_wfColour((uint8_t)(64 + d * 191 /
                                  (SPEC_RED_DB - SPEC_COLD_DB)));
}

/* Column the squelch bar holds, and the bar itself. */
static const color_t spec_held_col = { 230, 0, 230, 255 };
static const color_t spec_sql_col = { 255, 120, 0, 255 };

/*
 * Squelch bar across the bars: dotted, on the scale of the bars (a
 * level off the scale sits on its edge). While it is being set: solid
 * dashes and its level in dBm at the right end.
 */
static void _ui_spectrumSqlLine(int16_t sql, uint16_t x0, uint16_t w,
                                uint16_t top, uint16_t h, int16_t floor,
                                int16_t range, bool sqrt_scale, bool edit)
{
    uint16_t px;
    int16_t y;
    uint16_t dash = edit ? 4 : 2;

    if (h < 2)
        return;
    px = sqrt_scale ? _ui_rssi_px_sqrt(sql, h, floor, range)
                    : _ui_rssi_px(sql, h, floor, range);
    if (px < 1)
        px = 1;
    if (px > h)
        px = h;
    y = (int16_t)(top + h - px);
    for (uint16_t x = 0; x < w; x = (uint16_t)(x + 2 * dash))
    {
        uint16_t len = (uint16_t)((x + dash <= w) ? dash : w - x);

        gfx_drawRect((point_t){ (int16_t)(x0 + x), y }, len, 1,
                     spec_sql_col, true);
    }
    if (edit)
    {
        char lvl[8];
        uint16_t tw;
        int16_t ty;

        sniprintf(lvl, sizeof(lvl), "%d", (int)sql);
        tw = gfx_getTextWidth(FONT_SIZE_6PT, lvl);
        ty = (int16_t)(y - 2);
        if (ty < (int16_t)(top + gfx_getFontAscent(FONT_SIZE_6PT)))
            ty = (int16_t)(y + 2 + gfx_getFontAscent(FONT_SIZE_6PT));
        gfx_print((point_t){ (int16_t)(x0 + w - tw - 1), ty },
                  FONT_SIZE_6PT, TEXT_ALIGN_LEFT, spec_sql_col, "%s", lvl);
    }
}

/* Short name of the mode heard while holding, for the status line. */
static const char *_ui_spectrumModeName(uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_AM:    return "AM";
        case OPMODE_USB:   return "USB";
        case OPMODE_LSB:   return "LSB";
        case OPMODE_DMR:   return "DMR";
        case OPMODE_M17:   return "M17";
        case OPMODE_DSTAR: return "D-STAR";
        case OPMODE_NXDN:  return "NXDN";
        case OPMODE_DPMR:  return "dPMR";
        case OPMODE_YSF:   return "C4FM";
        case OPMODE_P25:   return "P25";
        case OPMODE_AUTO:  return "Auto";
        default:           return "FM";
    }
}

/* Spectrum bars of the columns, bottom at top + h. */
static void _ui_spectrumBars(const int16_t *live, const int16_t *peak,
                             uint8_t n, uint16_t x0, uint16_t bar_w,
                             uint16_t top, uint16_t h, int16_t floor,
                             int16_t range, uint8_t head, bool hold,
                             bool sqrt_scale)
{
    uint8_t mid = (uint8_t)(n / 2);
    int16_t noise = _ui_spectrumNoise(live, n);

    _ui_spectrumFade(live, n);
    for (uint8_t i = 0; i < n; i++)
    {
        uint16_t ph = sqrt_scale
                          ? _ui_rssi_px_sqrt(peak[i], h, floor, range)
                          : _ui_rssi_px(peak[i], h, floor, range);
        uint16_t lh = sqrt_scale
                          ? _ui_rssi_px_sqrt(live[i], h, floor, range)
                          : _ui_rssi_px(live[i], h, floor, range);
        uint16_t fh = sqrt_scale
                          ? _ui_rssi_px_sqrt(spec_fade[i], h, floor, range)
                          : _ui_rssi_px(spec_fade[i], h, floor, range);
        point_t origin;
        color_t live_col = _ui_spectrumBarColour(live[i], noise);

        /*
         * Colour the bar itself: yellow = tuned centre, green = scan
         * head, magenta = column held by the squelch bar. No
         * full-height vertical markers.
         */
        if (!hold && i == head)
            live_col = color_green;
        else if (hold && i == head && i != mid)
            live_col = spec_held_col;
        else if (i == mid)
            live_col = yellow_fab413;

        origin.x = (int16_t)(x0 + i * bar_w);
        if (ph > 0)
        {
            origin.y = (int16_t)(top + h - ph);
            gfx_drawRect(origin, bar_w, ph, color_grey, true);
        }
        if (fh > lh)
        {
            /* The fading level, in its colour at half brightness. */
            color_t fc = _ui_spectrumBarColour(spec_fade[i], noise);

            fc.r = (uint8_t)(fc.r / 2);
            fc.g = (uint8_t)(fc.g / 2);
            fc.b = (uint8_t)(fc.b / 2);
            origin.y = (int16_t)(top + h - fh);
            gfx_drawRect(origin, bar_w, (uint16_t)(fh - lh), fc, true);
        }
        if (lh > 0)
        {
            origin.y = (int16_t)(top + h - lh);
            gfx_drawRect(origin, bar_w, lh, live_col, true);
        }
        else if (i == head || i == mid)
        {
            /* Quiet bin: still show a 1 px tip so the marker moves. */
            origin.y = (int16_t)(top + h - 1);
            gfx_drawRect(origin, bar_w, 1, live_col, true);
        }
    }
}

/*
 * Waterfall rows, newest at the top, one pixel per sweep. Coloured by
 * the signal strength alone, not by the scale of the bars.
 */
static void _ui_spectrumWaterfall(uint8_t n, uint16_t x0, uint16_t bar_w,
                                  uint16_t top, uint16_t h)
{
    static uint8_t row[SPECTRUM_BINS_MAX];
    uint8_t rows = spectrum_wf_rows();

    if (h > rows)
        h = rows;
    for (uint16_t r = 0; r < h; r++)
    {
        if (!spectrum_wf_row((uint8_t)r, row, n))
            break;
        for (uint8_t i = 0; i < n; i++)
        {
            uint8_t t = _ui_wfLevel(row[i]);

            if (t == 0)
                continue;
            gfx_drawRect((point_t){ (int16_t)(x0 + i * bar_w),
                                    (int16_t)(top + r) },
                         bar_w, 1, _ui_wfColour(t), true);
        }
    }
}

/*
 * Top line while the squelch bar holds a column other than the centre:
 * that channel's name (memory spectrum) or that frequency, in magenta.
 */
static void _ui_spectrumHeldTop(const ui_state_t *ui_state, freq_t center,
                                freq_t step, uint8_t n)
{
    static uint16_t name_at = 0xffff;
    static char name[CPS_STR_SIZE];
    uint8_t idx = spectrum_hold_index();
    char txt[16];

    if (ui_state->spec_mem && ui_state->spec_mem_count > 0)
    {
        int total = ui_state->spec_mem_count;
        int at = ((int)ui_state->spec_mem_pos + (int)idx - (int)(n / 2)) %
                 total;
        channel_t ch;

        if (at < 0)
            at += total;
        /* Read once per channel held, not on every frame. */
        if (name_at != (uint16_t)at)
        {
            name[0] = '\0';
            if (mem_list_read(&mem_list, (uint16_t)at, &ch) == 0)
                sniprintf(name, sizeof(name), "%s", ch.name);
            name_at = (uint16_t)at;
        }
        _ui_spectrumFreqText(txt, sizeof(txt), mem_list.freq[at]);
        if (name[0] != '\0')
        {
            _ui_spectrumNamedTop(name, mem_list.freq[at]);
            return;
        }
    }
    else
    {
        name_at = 0xffff;
        _ui_spectrumFreqText(txt, sizeof(txt),
                             spectrum_bin_freq(center, step, n, idx));
    }
    gfx_print((point_t){ 0, layout.line1_pos.y }, layout.line1_font,
              TEXT_ALIGN_CENTER, spec_held_col, "%s", txt);
}

void _ui_drawSpectrum(ui_state_t *ui_state)
{
    static int16_t live[SPECTRUM_BINS_MAX];
    static int16_t peak[SPECTRUM_BINS_MAX];
    static const color_t mark_col = { 0, 200, 230, 255 };
    char step_buf[16];
    uint8_t n = spectrum_bin_count();
    uint8_t i;
    uint16_t plot_top;
    uint16_t plot_bot;
    uint16_t plot_h;
    uint16_t bar_w;
    uint16_t x0;
    uint16_t text_y;
    uint8_t head = 0;
    uint8_t view = last_state.settings.spectrum_view;
    bool hold = spectrum_is_hold();
    bool strip;
    const char *tag;
    freq_t center = spectrum_get_center();
    freq_t step = spectrum_get_step();
    bool mem = ui_state->spec_mem;
    int16_t range = ui_state->spec_range_db;
    int16_t floor;
    int16_t sql = spectrum_get_sql();
    bool auto_hold = hold && spectrum_is_auto_hold();
    bool sql_edit = ui_state->spec_sql_edit;

    if (range <= 0 || range > SPECTRUM_CEIL_DBM - SPECTRUM_FLOOR_DBM)
        range = SPECTRUM_CEIL_DBM - SPECTRUM_FLOOR_DBM;
    if (view >= SPEC_VIEW_COUNT)
        view = SPEC_VIEW_SPECTRUM;
    if (!mem)
        _ui_spectrumNames(center, step, n);

    gfx_clearScreen();
    _ui_drawMainTop(ui_state);
    if (auto_hold && n > 0 && spectrum_hold_index() != n / 2)
        /* Held by the squelch bar: what is heard, not the centre. */
        _ui_spectrumHeldTop(ui_state, center, step, n);
    else if (mem)
        /* Memory channels: the name of the centre one and its MHz. */
        _ui_spectrumNamedTop(ui_state->spec_mem_name, center);
    else if (spec_names.name[0] != '\0')
        /* VFO on a memory channel frequency: its name too. */
        _ui_spectrumNamedTop(spec_names.name, center);
    else
        _ui_drawMhzCentered(layout.line1_pos.y, layout.line1_font, center);

    if (n == 0 || n > SPECTRUM_BINS_MAX)
        return;

    spectrum_copy(live, peak, n);
    /*
     * HOLD: the sweep is stopped and the radio listens to the centre, or
     * to the column over the squelch bar; that column follows the
     * received level (spectrum_hold_sample()).
     */
    if (hold)
    {
        uint8_t h = spectrum_hold_index();

        if (h >= n)
            h = (uint8_t)(n / 2);
        head = h;
    }
    else
        head = (uint8_t)((spectrum_scan_pos() + n - 1) % n);
    floor = _ui_spectrumFloor(live, n, range);
    text_y = (uint16_t)(CONFIG_SCREEN_HEIGHT - 2);
    plot_top = (uint16_t)(layout.line2_pos.y);
    plot_bot = (uint16_t)(text_y - gfx_getFontHeight(FONT_SIZE_6PT));

    bar_w = (uint16_t)(CONFIG_SCREEN_WIDTH / n);
    if (bar_w < 1)
        bar_w = 1;
    x0 = (uint16_t)((CONFIG_SCREEN_WIDTH - bar_w * n) / 2);

    /*
     * First and last frequency swept, in small print at the two ends,
     * above the plot. Not for a list of memory channels: its columns are
     * not evenly spaced.
     */
    if (!mem)
    {
        freq_t lo = spectrum_bin_freq(center, step, n, 0);
        freq_t hi = spectrum_bin_freq(center, step, n, (uint8_t)(n - 1));
        uint16_t fh = gfx_getFontHeight(FONT_SIZE_6PT);
        int16_t base = (int16_t)(plot_top + gfx_getFontAscent(FONT_SIZE_6PT));
        char edge[16];

        if (plot_bot > plot_top + fh + 8)
        {
            _ui_spectrumFreqText(edge, sizeof(edge), lo);
            gfx_print((point_t){ 2, base }, FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
                      color_grey, "%s", edge);
            _ui_spectrumFreqText(edge, sizeof(edge), hi);
            gfx_print((point_t){ (int16_t)(CONFIG_SCREEN_WIDTH - 2 -
                                 gfx_getTextWidth(FONT_SIZE_6PT, edge)),
                                 base },
                      FONT_SIZE_6PT, TEXT_ALIGN_LEFT, color_grey, "%s",
                      edge);
            plot_top = (uint16_t)(plot_top + fh + 1);
        }
    }

    /*
     * Marker strip above the plot: memory channels (VFO analyser) and,
     * without bars to colour, the centre and the scan head.
     */
    strip = !mem || view == SPEC_VIEW_WATERFALL;
    if (strip && plot_bot > plot_top + 6)
    {
        for (i = 0; i < n; i++)
        {
            color_t c;

            if (view == SPEC_VIEW_WATERFALL && !hold && i == head)
                c = color_green;
            else if (view == SPEC_VIEW_WATERFALL && auto_hold && i == head)
                c = spec_held_col;
            else if (view == SPEC_VIEW_WATERFALL && i == n / 2)
                c = yellow_fab413;
            else if (!mem && _ui_spectrumMarked(i))
                c = mark_col;
            else
                continue;
            gfx_drawRect((point_t){ (int16_t)(x0 + i * bar_w),
                                    (int16_t)plot_top },
                         bar_w, 2, c, true);
        }
        plot_top = (uint16_t)(plot_top + 3);
    }
    plot_h = (plot_bot > plot_top) ? (uint16_t)(plot_bot - plot_top) : 1;

    switch (view)
    {
        case SPEC_VIEW_WATERFALL:
            _ui_spectrumWaterfall(n, x0, bar_w, plot_top, plot_h);
            break;
        case SPEC_VIEW_BOTH:
        {
            /*
             * Bars on the upper half, on a square-root scale so weak
             * signals still show in the smaller height, a 1 px gap, the
             * waterfall below.
             */
            uint16_t bars_h = (uint16_t)(plot_h / 2);
            uint16_t wf_top = (uint16_t)(plot_top + bars_h + 1);

            _ui_spectrumBars(live, peak, n, x0, bar_w, plot_top, bars_h,
                             floor, range, auto_hold || !hold ? head : n,
                             hold, true);
            if (sql != 0)
                _ui_spectrumSqlLine(sql, x0, (uint16_t)(bar_w * n),
                                    plot_top, bars_h, floor, range, true,
                                    sql_edit);
            if (plot_bot > wf_top)
                _ui_spectrumWaterfall(n, x0, bar_w, wf_top,
                                      (uint16_t)(plot_bot - wf_top));
            break;
        }
        default:
            _ui_spectrumBars(live, peak, n, x0, bar_w, plot_top, plot_h,
                             floor, range, auto_hold || !hold ? head : n,
                             hold, false);
            if (sql != 0)
                _ui_spectrumSqlLine(sql, x0, (uint16_t)(bar_w * n),
                                    plot_top, plot_h, floor, range, false,
                                    sql_edit);
            break;
    }

    if (mem)
        sniprintf(step_buf, sizeof(step_buf), "M%u/%u",
                  (unsigned)(ui_state->spec_mem_pos + 1),
                  (unsigned)ui_state->spec_mem_count);
    else
        _ui_format_step(step_buf, sizeof(step_buf), step);
    gfx_print((point_t){ 2, text_y }, FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
              color_white, "%s", step_buf);
    tag = "SCAN";
    if (hold)
    {
        static char hold_tag[16];
        uint8_t m = spectrum_rx_mode();

        /* SQL: held by the squelch bar, HOLD: by #. FM shows no mode. */
        if (m == OPMODE_FM)
            sniprintf(hold_tag, sizeof(hold_tag), "%s",
                      auto_hold ? "SQL" : "HOLD");
        else
            sniprintf(hold_tag, sizeof(hold_tag), "%s %s",
                      auto_hold ? "SQL" : "HOLD", _ui_spectrumModeName(m));
        tag = hold_tag;
    }
    {
        uint16_t tw = gfx_getTextWidth(FONT_SIZE_6PT, tag);
        uint16_t sw = gfx_getTextWidth(FONT_SIZE_6PT, step_buf);
        uint16_t x = (CONFIG_SCREEN_WIDTH > tw + 2)
                         ? (uint16_t)(CONFIG_SCREEN_WIDTH - tw - 2)
                         : 0;
        char cols[24];
        uint16_t cw;

        gfx_print((point_t){ x, text_y }, FONT_SIZE_6PT, TEXT_ALIGN_LEFT,
                  color_white, "%s", tag);

        /*
         * Column count and a reduced range, between step and SCAN; the
         * squelch bar level after them (only that while it is set).
         */
        if (sql_edit)
            sniprintf(cols, sizeof(cols), "Sql %ddBm", (int)sql);
        else if (range < SPECTRUM_CEIL_DBM - SPECTRUM_FLOOR_DBM)
            sniprintf(cols, sizeof(cols), "x%u %ddB", (unsigned)n,
                      (int)range);
        else
            sniprintf(cols, sizeof(cols), "x%u", (unsigned)n);
        if (!sql_edit && sql != 0)
        {
            size_t l = strlen(cols);

            sniprintf(cols + l, sizeof(cols) - l, " S%d", (int)sql);
        }
        cw = gfx_getTextWidth(FONT_SIZE_6PT, cols);
        if (x > sw + cw + 8)
        {
            uint16_t left = (uint16_t)(2 + sw);
            uint16_t cx = (uint16_t)(left + (x - left - cw) / 2);

            gfx_print((point_t){ cx, text_y }, FONT_SIZE_6PT,
                      TEXT_ALIGN_LEFT,
                      (sql_edit || sql != 0) ? spec_sql_col : color_white,
                      "%s", cols);
        }
    }
}

/*
 * Close call: the captures, the strongest first, the one listened to
 * selected with the mode heard and its level now; the keys at the bottom.
 */
void _ui_drawCloseCall(void)
{
    static const char *const band[] = { "VHF+UHF", "VHF", "UHF" };
    static ccView_t v;
    const fontSize_t small = FONT_SIZE_6PT;
    const uint16_t small_h = gfx_getFontHeight(small);
    const uint16_t keys_y = (uint16_t)(CONFIG_SCREEN_HEIGHT - 2);
    const uint16_t info_y = (uint16_t)(keys_y - small_h);
    point_t pos = layout.line1_pos;
    uint8_t rows;
    uint8_t first = 0;
    int sel;
    char txt[24];

    close_call_view(&v);
    sel = cc_list_find(&v.list, v.heard);
    rows = (uint8_t)((info_y - small_h - pos.y) / layout.menu_h + 1);
    if (sel >= rows)
        first = (uint8_t)(sel - rows + 1);

    gfx_clearScreen();
    gfx_print(layout.top_pos, layout.top_font, TEXT_ALIGN_CENTER,
              color_white, "Close Call");

    if (v.list.n == 0)
        gfx_print((point_t){ 0, (int16_t)(CONFIG_SCREEN_HEIGHT / 2) },
                  layout.menu_font, TEXT_ALIGN_CENTER, color_white,
                  "Searching...");
    for (uint8_t i = first; i < v.list.n && i < first + rows; i++)
    {
        const ccHit_t *h = &v.list.hit[i];
        color_t col = color_white;
        int dbm = h->dbm;
        const char *mode = "";

        if (i == sel)
        {
            col = ui_drawSelection(pos.y - layout.menu_h + 3, layout.menu_h,
                                   false);
            dbm = v.heard_dbm;
#ifdef CONFIG_DVAUTO
            mode = _ui_autoHeard();
            if (mode == NULL)
                mode = "";
#endif
        }
        /* 446.00625: the last digits tell PMR446 and 6.25 kHz channels */
        gfx_print(pos, layout.menu_font, TEXT_ALIGN_LEFT, col, "%u.%05u",
                  (unsigned)(h->freq / 1000000),
                  (unsigned)(h->freq % 1000000 / 10));
        sniprintf(txt, sizeof(txt), "%s %d", mode, dbm);
        gfx_print(pos, layout.menu_font, TEXT_ALIGN_RIGHT, col, "%s", txt);
        pos.y += layout.menu_h;
    }

    if (v.heard != 0)
        sniprintf(txt, sizeof(txt), "Listening");
    else if (v.counting)
        sniprintf(txt, sizeof(txt), "Counter");
    else
        sniprintf(txt, sizeof(txt), "%u.%02u MHz",
                  (unsigned)(v.at / 1000000),
                  (unsigned)(v.at % 1000000 / 10000));
    gfx_print((point_t){ 2, (int16_t)info_y }, small, TEXT_ALIGN_LEFT,
              ui_theme()->text_soft, "%s", txt);
    sniprintf(txt, sizeof(txt), "0:%s", band[v.band]);
    gfx_print((point_t){ 2, (int16_t)info_y }, small, TEXT_ALIGN_RIGHT,
              ui_theme()->text_soft, "%s", txt);
    gfx_print((point_t){ 0, (int16_t)keys_y }, small, TEXT_ALIGN_CENTER,
              ui_theme()->text_soft, "%s",
              (v.heard != 0) ? "OK:VFO  *:Save  #:Next" : "Esc:Quit");
}
