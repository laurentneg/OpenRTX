/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Sonde M20 (loadable app): the flat discriminator at 48 kHz into the M20
 * decoder (protocols/sonde/decm20.h). Receive only. Each decoded frame is
 * shown and, when the serial output is on and the frame has a position,
 * sent on the programming cable as the 29-byte frame of the UV-K5 sonde
 * overlays (sonde_frame.h), at 38400 baud, the UV-K1 map app's rate.
 *
 * Keys: Up/Down move the receiver 5 kHz, 4 back to the channel
 * frequency, 6 the serial output.
 */

#include "oapp.h"
#include "app_ui.h"
#include "protocols/sonde/decm20.h"
#include "protocols/sonde/sonde_frame.h"

#define SERIAL_BAUD 38400u
#define ACTIVE_MS 3000u /* shown as heard this long after a frame */
#define STEP_HZ 5000
#define OFFSET_MAX 50000

typedef struct {
    sonde_info_t info; /* last frame                      */
    uint32_t frames;   /* frames decoded since launch     */
    uint32_t sent;     /* frames sent on the cable        */
    uint32_t last;     /* ticks of the last frame, 0 none */
} status_t;

static const oapp_host_t *H;
static decm20_t dec;
static status_t st;
static volatile bool serial_on;
static bool link_open; /* RTX thread */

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

static void frame_done(void)
{
    sonde_info_t info;
    uint8_t pkt[SONDE_FRAME_LEN];
    bool send;

    memset(&info, 0, sizeof(info));
    if (!decm20_parse(&dec, &info))
        return;
    decm20_sensors(&info);
    send = serial_on && (info.flags & SONDE_HAS_POS) != 0;
    if (send)
        sonde_frame_build(&info, pkt);

    H->lock();
    st.info = info;
    st.frames++;
    if (send)
        st.sent++;
    st.last = H->ticks_ms() | 1u;
    H->unlock();

    if (send)
        H->serial_write(pkt, sizeof(pkt));
    H->redraw();
}

static void rx_start(void)
{
    decm20_init(&dec);
}

static void rx_stop(void)
{
    link_set(false);
}

static void rx_samples(const int16_t *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        /* 12 bits, centred, as the UV-K5 ADC gave them. */
        uint16_t v = (uint16_t)((s[i] >> 4) + 2048);

        if (decm20_push(&dec, v)) {
            frame_done();
            decm20_rearm(&dec);
        }
    }
}

static void rx_poll(void)
{
    link_set(serial_on);
}

static bool busy(void)
{
    uint32_t last;

    H->lock();
    last = st.last;
    H->unlock();
    return last != 0 && (H->ticks_ms() - last) < ACTIVE_MS;
}

/* ------------------------------------------------------------ UI */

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

static void draw(void)
{
    const uint8_t big = OAPP_FONT_8PT;
    const int16_t lh = H->font_height(big);
    const uint32_t white = oapp_theme(OAPP_THEME_TEXT);
    const uint32_t grey = oapp_theme(OAPP_THEME_SOFT);
    status_t s;
    char a[24], b[24];
    int16_t y;

    H->lock();
    s = st;
    H->unlock();

    H->clear();
    y = H->title("Sonde M20", serial_on ? "SER" : NULL,
                 oapp_theme(OAPP_THEME_GOOD));
    y = (int16_t)(y + 1 + H->font_ascent(big));
    if (s.frames == 0) {
        ui_left(y, big, grey, "Waiting for a frame");
        y = (int16_t)(y + lh);
        ui_left(y, OAPP_FONT_6PT, oapp_theme(OAPP_THEME_DIM),
                "Set the VFO on the sonde first");
    } else {
        const sonde_info_t *in = &s.info;

        ui_left(y, big, busy() ? white : grey, in->id);
        y = (int16_t)(y + lh);
        if (in->flags & SONDE_HAS_POS) {
            coord(a, sizeof(a), in->latS, 'N', 'S');
            coord(b, sizeof(b), in->lonS, 'E', 'W');
            ui_left(y, big, white, a);
            ui_right(y, big, white, b);
        } else {
            ui_left(y, big, grey, "No GPS fix");
        }
        y = (int16_t)(y + lh);
        snprintf(a, sizeof(a), "Alt %ld m", (long)in->alt_m);
        ui_left(y, big, white, a);
        if (in->flags & SONDE_HAS_VEL) {
            int v = in->vs_dm;

            snprintf(b, sizeof(b), "VS %c%d.%d", v < 0 ? '-' : '+', abs(v) / 10,
                     abs(v) % 10);
            ui_right(y, big, white, b);
        }
        y = (int16_t)(y + lh);
        if (in->flags & SONDE_HAS_VEL) {
            snprintf(a, sizeof(a), "HS %u m/s", (unsigned)in->hs_ms);
            snprintf(b, sizeof(b), "Hdg %u", sonde_heading(in));
            ui_left(y, big, white, a);
            ui_right(y, big, white, b);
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
        ui_left(y, big, white, a);
        ui_right(y, big, white, b);
    }

    if (s.frames == 0) {
        snprintf(a, sizeof(a), "Frames 0");
    } else {
        uint32_t age = (H->ticks_ms() - s.last) / 1000u;

        if (age > 999)
            age = 999;
        snprintf(a, sizeof(a), "Frames %lu, %lus ago",
                 (unsigned long)(s.frames % 100000u), (unsigned long)age);
    }
    ui_footer(a, "6:serial");
}

static void key(uint32_t keys, bool long_press)
{
    int32_t off = H->rx_offset();

    if (keys & (OAPP_KEY_UP | OAPP_KNOB_RIGHT))
        off += STEP_HZ;
    else if (keys & (OAPP_KEY_DOWN | OAPP_KNOB_LEFT))
        off -= STEP_HZ;
    else if (keys & OAPP_KEY_4)
        off = 0;
    else if ((keys & OAPP_KEY_6) && !long_press)
        serial_on = !serial_on;
    if (off > OFFSET_MAX)
        off = OFFSET_MAX;
    if (off < -OFFSET_MAX)
        off = -OFFSET_MAX;
    H->set_rx_offset(off);
    H->redraw();
}

int app_init(const oapp_host_t *host)
{
    H = host;
    memset(&st, 0, sizeof(st));
    /* Positions for the Android app on the programming cable. */
    serial_on = true;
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

OAPP_DECLARE("Sonde M20", "1.0", OAPP_F_RX | OAPP_F_SERIAL, &ops);
