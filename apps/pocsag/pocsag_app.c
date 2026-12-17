/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * POCSAG (loadable app): pager messages on the channel frequency, at 512,
 * 1200 and 2400 baud at once (pocsag.h). Receive only. The last messages
 * are kept on the screen; with the serial output on, each one also goes
 * to the programming cable as a multimon-ng line ("POCSAG1200: Address:
 * ... Function: ... Alpha: ..."), at 115200 baud.
 *
 * Keys: Up/Down go through the messages, 5 the text (auto from the
 * function bits, numeric, alphanumeric), 6 the serial output, 0 clears.
 */

#include "oapp.h"
#include "app_ui.h"
#include "pocsag.h"

#define FS 24000u /* the 48 kHz input, two samples averaged */
#define LOG_MAX 8 /* messages kept */
#define SERIAL_BAUD 115200u
#define ACTIVE_MS 2000u
#define LINE_CHARS 25 /* 6 pt text on the 160 px screen */

static const uint16_t bauds[3] = { 512, 1200, 2400 };
static const char *const mode_name[3] = { "Auto", "Num", "Alpha" };

typedef struct {
    pocsag_msg_t msg;
    uint32_t when; /* ticks */
} entry_t;

static const oapp_host_t *H;
static pocsag_rx_t rx[3];
static entry_t log_[LOG_MAX];
static uint8_t log_head;  /* next free entry */
static uint8_t log_count;
static uint32_t total;    /* messages since launch */
static uint32_t last_rx;  /* ticks of the last message */
static uint8_t sel;       /* 0 newest */
static uint8_t text_mode; /* POCSAG_TEXT_* */
static volatile bool serial_on;
static bool link_open;    /* RTX thread */
static int32_t half;      /* first sample of a pair */
static bool have_half;
static char line[POCSAG_TEXT_MAX + 64];

/* ------------------------------------------------------------ RTX */

static void link_set(bool open)
{
    if (open == link_open)
        return;
    link_open = open;
    if (open)
        H->serial_open(SERIAL_BAUD, false);
    else
        H->serial_close();
}

static void heard(const pocsag_msg_t *m, void *ctx)
{
    entry_t *e;

    (void)ctx;
    H->lock();
    e = &log_[log_head];
    e->msg = *m;
    e->when = H->ticks_ms();
    log_head = (uint8_t)((log_head + 1u) % LOG_MAX);
    if (log_count < LOG_MAX)
        log_count++;
    total++;
    last_rx = e->when | 1u;
    sel = 0;
    H->unlock();

    if (serial_on) {
        int n;

        if (m->nbits == 0)
            n = snprintf(line, sizeof(line),
                         "POCSAG%u: Address: %7lu  Function: %u\r\n",
                         (unsigned)m->baud, (unsigned long)m->ric,
                         (unsigned)m->func);
        else
            n = snprintf(line, sizeof(line),
                         "POCSAG%u: Address: %7lu  Function: %u  %s: %s\r\n",
                         (unsigned)m->baud, (unsigned long)m->ric,
                         (unsigned)m->func, m->alpha ? "Alpha" : "Numeric",
                         m->text);
        if (n > (int)sizeof(line) - 1)
            n = (int)sizeof(line) - 1;
        if (n > 0)
            H->serial_write((const uint8_t *)line, (size_t)n);
    }
    H->redraw();
}

static void rx_start(void)
{
    for (int i = 0; i < 3; i++) {
        rx[i].text_mode = text_mode;
        pocsag_init(&rx[i], bauds[i], FS, heard, NULL);
    }
    have_half = false;
}

static void rx_stop(void)
{
    link_set(false);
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

static void rx_poll(void)
{
    link_set(serial_on);
    for (int i = 0; i < 3; i++)
        rx[i].text_mode = text_mode;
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
    entry_t e;
    uint8_t count, idx;
    uint32_t n;
    char a[40], b[24], txt[POCSAG_TEXT_MAX + 1];
    int16_t y, bottom;

    H->lock();
    count = log_count;
    if (sel >= count && count > 0)
        sel = (uint8_t)(count - 1u);
    idx = (uint8_t)((log_head + LOG_MAX - 1u - sel) % LOG_MAX);
    e = log_[idx];
    n = total;
    H->unlock();

    H->clear();
    y = H->title("POCSAG", serial_on ? "SER" : NULL,
                 oapp_theme(OAPP_THEME_GOOD));
    y = (int16_t)(y + 1 + H->font_ascent(big));
    bottom = ui_footerTop();

    if (count == 0) {
        ui_left(y, big, grey, "Waiting for a page");
        y = (int16_t)(y + H->font_height(big));
        ui_left(y, sm, dim, "512, 1200 and 2400 baud");
        y = (int16_t)(y + H->font_height(sm) + 1);
        snprintf(a, sizeof(a), "Text: %s", mode_name[text_mode]);
        ui_left(y, sm, dim, a);
    } else {
        const pocsag_msg_t *m = &e.msg;
        bool alpha = m->alpha;
        const char *p;

        if (text_mode == POCSAG_TEXT_NUMERIC)
            alpha = false;
        else if (text_mode == POCSAG_TEXT_ALPHA)
            alpha = true;
        pocsag_text(m->bits, m->nbits, alpha, txt);

        snprintf(a, sizeof(a), "%lu", (unsigned long)m->ric);
        ui_left(y, big, white, a);
        snprintf(b, sizeof(b), "F%u %u", (unsigned)m->func, (unsigned)m->baud);
        ui_right(y, big, grey, b);
        y = (int16_t)(y + H->font_height(big));

        if (m->nbits == 0)
            snprintf(txt, sizeof(txt), "(tone only)");
        p = txt;
        while (*p != '\0') {
            if (y + H->font_height(sm) > bottom)
                break;
            p = wrap(p, a, LINE_CHARS);
            ui_left(y, sm, m->nbits == 0 ? dim : white, a);
            y = (int16_t)(y + H->font_height(sm));
        }
    }

    if (count == 0) {
        snprintf(a, sizeof(a), "Pages 0");
    } else {
        uint32_t age = (H->ticks_ms() - e.when) / 1000u;

        if (age > 9999)
            age = 9999;
        snprintf(a, sizeof(a), "%u/%u %lus  %s", (unsigned)sel + 1u,
                 (unsigned)count, (unsigned long)age, mode_name[text_mode]);
    }
    (void)n;
    ui_footer(a, "5:txt 6:ser 0:clr");
}

static void key(uint32_t keys, bool long_press)
{
    if (long_press)
        return;
    H->lock();
    if (keys & (OAPP_KEY_DOWN | OAPP_KNOB_RIGHT)) {
        if (sel + 1u < log_count)
            sel++;
    } else if (keys & (OAPP_KEY_UP | OAPP_KNOB_LEFT)) {
        if (sel > 0)
            sel--;
    } else if (keys & OAPP_KEY_0) {
        log_count = 0;
        log_head = 0;
        sel = 0;
    } else if (keys & OAPP_KEY_5) {
        text_mode = (uint8_t)((text_mode + 1u) % 3u);
    } else if (keys & OAPP_KEY_6) {
        serial_on = !serial_on;
    }
    H->unlock();
    H->redraw();
}

int app_init(const oapp_host_t *host)
{
    H = host;
    log_head = 0;
    log_count = 0;
    total = 0;
    last_rx = 0;
    sel = 0;
    text_mode = POCSAG_TEXT_AUTO;
    serial_on = false;
    link_open = false;
    return 0;
}

static const oapp_ops_t ops = {
    .size = sizeof(oapp_ops_t),
    .init = oapp_sdk_init,
    .rx_start = rx_start,
    .rx_stop = rx_stop,
    .rx_samples = rx_samples,
    .rx_poll = rx_poll,
    .busy = busy,
    .draw = draw,
    .key = key,
};

OAPP_DECLARE("POCSAG", "1.0", OAPP_F_RX | OAPP_F_SERIAL, &ops);
