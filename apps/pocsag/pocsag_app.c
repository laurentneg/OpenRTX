/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * POCSAG (loadable app): pager messages on the channel frequency, at 512,
 * 1200 and 2400 baud at once (pocsag.h). Receive only. The last messages
 * are kept on the screen. Only text pages are kept (function 1-3, mostly
 * readable): tone-only, numeric and damaged pages are dropped.
 *
 * Keys: Up/Down scroll the message, then go to the next or the previous
 * one; 0 deletes the shown message (held: deletes them all).
 */

#include "oapp.h"
#include "app_ui.h"
#include "pocsag.h"

#define FS 24000u     /* the 48 kHz input, two samples averaged */
#define LOG_MAX 8     /* messages kept */
#define ACTIVE_MS 2000u
#define LINE_CHARS 25 /* 6 pt text on the 160 px screen */

static const uint16_t bauds[3] = { 512, 1200, 2400 };

typedef struct {
    uint32_t ric;
    uint32_t when; /* ticks */
    uint16_t baud;
    uint8_t func;
    char text[POCSAG_TEXT_MAX + 1];
} entry_t;

static const oapp_host_t *H;
static pocsag_rx_t rx[3];
static entry_t log_[LOG_MAX]; /* newest first */
static uint8_t log_count;
static uint32_t last_rx;      /* ticks of the last message */
static uint8_t sel;           /* shown message, 0 newest */
static uint8_t scroll;        /* first text line shown */
static uint8_t lines;         /* text lines of the shown message (last draw) */
static uint8_t fit;           /* text lines the screen holds (last draw) */
static int32_t half;          /* first sample of a pair */
static bool have_half;

/* ------------------------------------------------------------ RTX */

/*
 * Only text pages are kept: not tone-only or numeric pages, nor a text
 * that is mostly damaged characters ('?') or empty.
 */
static bool worth_showing(const pocsag_msg_t *m)
{
    unsigned n = 0, bad = 0, letters = 0;

    if (m->nbits == 0 || !m->alpha)
        return false;
    for (const char *p = m->text; *p != '\0'; p++, n++) {
        if (*p == '?')
            bad++;
        else if (*p != ' ')
            letters++;
    }
    return letters >= 2 && bad * 4u <= n;
}

static void heard(const pocsag_msg_t *m, void *ctx)
{
    entry_t *e;

    (void)ctx;
    if (!worth_showing(m))
        return;
    H->lock();
    if (log_count < LOG_MAX)
        log_count++;
    memmove(&log_[1], &log_[0], (log_count - 1u) * sizeof(entry_t));
    e = &log_[0];
    e->ric = m->ric;
    e->func = m->func;
    e->baud = m->baud;
    e->when = H->ticks_ms();
    memcpy(e->text, m->text, sizeof(e->text));
    last_rx = e->when | 1u;
    /* Reading an older message: it stays on the screen. */
    if (sel > 0 || scroll > 0) {
        if (sel + 1u < log_count)
            sel++;
    }
    H->unlock();
    H->redraw();
}

static void rx_start(void)
{
    for (int i = 0; i < 3; i++)
        pocsag_init(&rx[i], bauds[i], FS, heard, NULL);
    have_half = false;
}

static void rx_samples(const int16_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (!have_half) {
            half = s[i];
            have_half = true;
            continue;
        }
        have_half = false;
        {
            int16_t x = (int16_t)((half + s[i]) / 2);

            pocsag_push(&rx[0], x);
            pocsag_push(&rx[1], x);
            pocsag_push(&rx[2], x);
        }
    }
}

static bool busy(void)
{
    uint32_t last;

    if (rx[0].synced || rx[1].synced || rx[2].synced)
        return true;
    H->lock();
    last = last_rx;
    H->unlock();
    return last != 0 && (H->ticks_ms() - last) < ACTIVE_MS;
}

/* ------------------------------------------------------------ UI */

/* Next line of text, cut at a space when there is one. */
static const char *wrap(const char *s, char *out, unsigned width)
{
    unsigned n = 0, cut = 0;

    while (s[n] != '\0' && n < width) {
        if (s[n] == ' ')
            cut = n;
        n++;
    }
    if (s[n] != '\0' && cut > width / 2)
        n = cut;
    memcpy(out, s, n);
    out[n] = '\0';
    s += n;
    while (*s == ' ')
        s++;
    return s;
}

static void draw(void)
{
    const uint8_t big = OAPP_FONT_8PT;
    const uint8_t sm = OAPP_FONT_6PT;
    const uint32_t white = oapp_theme(OAPP_THEME_TEXT);
    const uint32_t grey = oapp_theme(OAPP_THEME_SOFT);
    const uint32_t dim = oapp_theme(OAPP_THEME_DIM);
    static entry_t e;
    uint8_t count, cur;
    char a[LINE_CHARS + 16], b[24];
    int16_t y, bottom;

    H->lock();
    count = log_count;
    if (sel >= count && count > 0)
        sel = (uint8_t)(count - 1u);
    cur = sel;
    if (count > 0)
        e = log_[cur];
    H->unlock();

    H->clear();
    y = H->title("POCSAG", NULL, 0);
    y = (int16_t)(y + 1 + H->font_ascent(big));
    bottom = ui_footerTop();
    lines = 0;
    fit = 0;

    if (count == 0) {
        ui_left(y, big, grey, "Waiting for a page");
        y = (int16_t)(y + H->font_height(big));
        ui_left(y, sm, dim, "512, 1200 and 2400 baud");
        snprintf(a, sizeof(a), "0/0");
    } else {
        const char *p = e.text;
        uint32_t age = (H->ticks_ms() - e.when) / 1000u;
        char unit = 's';
        uint8_t ln = 0;

        snprintf(a, sizeof(a), "%lu", (unsigned long)e.ric);
        ui_left(y, big, white, a);
        snprintf(b, sizeof(b), "F%u %u", (unsigned)e.func, (unsigned)e.baud);
        ui_right(y, big, grey, b);
        y = (int16_t)(y + H->font_height(big));

        while (*p != '\0') {
            p = wrap(p, a, LINE_CHARS);
            if (ln >= scroll && y + H->font_height(sm) <= bottom) {
                ui_left(y, sm, white, a);
                y = (int16_t)(y + H->font_height(sm));
                fit++;
            }
            ln++;
        }
        lines = ln;

        if (age >= 3600u) {
            age /= 3600u;
            unit = 'h';
        } else if (age >= 60u) {
            age /= 60u;
            unit = 'm';
        }
        if (age > 99u)
            age = 99u;
        snprintf(a, sizeof(a), "%u/%u %lu%c", (unsigned)cur + 1u,
                 (unsigned)count, (unsigned long)age, unit);
    }
    /* More text below: say so where the keys are. */
    ui_footer(a, (scroll + fit < lines) ? "v more  0:del" : "0:del");
}

static void key(uint32_t keys, bool long_press)
{
    if (long_press) {
        if (keys & OAPP_KEY_0) {
            H->lock();
            log_count = 0;
            sel = 0;
            scroll = 0;
            H->unlock();
            H->redraw();
        }
        return;
    }
    H->lock();
    if (keys & (OAPP_KEY_DOWN | OAPP_KNOB_RIGHT)) {
        if (scroll + fit < lines) {
            scroll++;
        } else if (sel + 1u < log_count) {
            sel++;
            scroll = 0;
        }
    } else if (keys & (OAPP_KEY_UP | OAPP_KNOB_LEFT)) {
        if (scroll > 0) {
            scroll--;
        } else if (sel > 0) {
            sel--;
            scroll = 0;
        }
    } else if (keys & OAPP_KEY_0) {
        if (sel < log_count) {
            memmove(&log_[sel], &log_[sel + 1u],
                    (log_count - 1u - sel) * sizeof(entry_t));
            log_count--;
            if (sel >= log_count && sel > 0)
                sel--;
            scroll = 0;
        }
    }
    H->unlock();
    H->redraw();
}

int app_init(const oapp_host_t *host)
{
    H = host;
    log_count = 0;
    last_rx = 0;
    sel = 0;
    scroll = 0;
    lines = 0;
    fit = 0;
    return 0;
}

static const oapp_ops_t ops = {
    .size = sizeof(oapp_ops_t),
    .init = oapp_sdk_init,
    .rx_start = rx_start,
    .rx_samples = rx_samples,
    .busy = busy,
    .draw = draw,
    .key = key,
};

OAPP_DECLARE("POCSAG", "1.3", OAPP_F_RX, &ops);
