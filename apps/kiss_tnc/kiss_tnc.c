/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * KISS TNC (loadable app), after App/apps/kisstnc of the UV-K1/K5 v3
 * custom firmware (Johan Denoyer F4WAT, Apache-2.0): the radio as the TNC
 * of APRSdroid or any KISS client on the programming cable. Bell 202 AFSK
 * 1200 baud on the channel frequency (protocols/aprs/afsk1200.h), KISS on
 * the cable (protocols/aprs/kiss.h): every AX.25 frame heard goes to the
 * host, every data frame from the host is sent once the channel is clear
 * (p-persistence, KISS TXDELAY and P).
 *
 * Keys: 2 sends a test frame to the host, 3 RX only, 4 the cable rate.
 */

#include "oapp.h"
#include "app_ui.h"
#include "protocols/aprs/afsk1200.h"
#include "protocols/aprs/kiss.h"

#define KISS_DECIM (AFSK_TX_RATE / AFSK_RX_RATE) /* 5 */
#define SLOT_MS 50  /* channel access slots, as the K5 */
#define BUSY_MAX 60 /* serve a waiting frame anyway after 3 s */
/*
 * Tone level: the M17 deviation word puts 23000 counts at 2400 Hz; APRS
 * is sent at about 3 kHz, 2800 Hz here.
 */
#define KISS_TX_AMP ((23000 * 2800) / 2400)

typedef struct {
    uint32_t rx;         /* frames heard and given to the host     */
    uint32_t tx;         /* frames sent on the air                 */
    uint32_t dropped;    /* host frames not sent                   */
    uint32_t line_err;   /* bytes received with a line error       */
    uint32_t host_bytes; /* bytes received from the host           */
    char call[10];       /* source of the last frame heard         */
    int16_t rssi;        /* RSSI of the last frame heard, dBm      */
    bool sending;
} status_t;

static const oapp_host_t *H;
static afsk_demod_t dem;
static afsk_mod_t mod;
static kiss_rx_t kin;
static uint8_t enc[2 * AX25_FRAME_MAX + 3];
static uint16_t ser[64];
static status_t st;

static bool link_open; /* RTX thread */
static volatile bool rx_only;
/* Cable rate: the host's (APRSdroid: Preferences > TNC > baud rate). */
static const uint32_t bauds[] = { 115200u, 57600u, 38400u, 19200u, 9600u };
static volatile uint8_t baud_sel;
static uint8_t baud_set = 0xFFu;
static uint32_t slot_start;
static unsigned busy_slots;
static int32_t dec_acc;
static unsigned dec_n;

/* ------------------------------------------------------------ host link */

/* A frame to the host, as one KISS data frame (UI or RTX thread). */
static void to_host(const uint8_t *f, uint16_t n)
{
    size_t len;

    H->lock();
    len = kiss_encode(f, n, enc, sizeof(enc));
    if (len > 0)
        H->serial_write(enc, len);
    H->unlock();
}

/* "N0CALL-7" from an AX.25 address. */
static void call_of(const uint8_t *a, char *out)
{
    char *o = out;
    uint8_t ssid = (uint8_t)((a[6] >> 1) & 15u);

    for (int i = 0; i < 6; i++) {
        char c = (char)(a[i] >> 1);

        if (c != ' ')
            *o++ = c;
    }
    if (ssid >= 10) {
        *o++ = '-';
        *o++ = '1';
        *o++ = (char)('0' + ssid - 10);
    } else if (ssid > 0) {
        *o++ = '-';
        *o++ = (char)('0' + ssid);
    }
    *o = '\0';
}

static void heard(const uint8_t *f, uint16_t n, void *ctx)
{
    int16_t rssi = H->rssi();

    (void)ctx;
    to_host(f, n);
    H->lock();
    st.rx++;
    if (n >= 14)
        call_of(f + 7, st.call);
    st.rssi = rssi;
    H->unlock();
    H->redraw();
}

static void link_set(bool open)
{
    if (open == link_open) {
        /* A rate chosen on the screen meanwhile. */
        if (open && baud_set != baud_sel) {
            baud_set = baud_sel;
            H->serial_baud(bauds[baud_set]);
        }
        return;
    }
    link_open = open;
    if (open) {
        baud_set = baud_sel;
        H->serial_open(bauds[baud_set], true);
    } else {
        H->serial_close();
        baud_set = 0xFFu;
    }
}

static void poll_host(void)
{
    size_t n;
    uint32_t bytes = 0, errs = 0;

    while ((n = H->serial_read(ser, sizeof(ser) / sizeof(ser[0]))) > 0) {
        for (size_t i = 0; i < n; i++) {
            if (ser[i] & 0x100u) {
                errs++;
                kiss_abort(&kin);
                continue;
            }
            bytes++;
            kiss_byte(&kin, (uint8_t)ser[i]);
        }
    }
    if (bytes != 0 || errs != 0) {
        H->lock();
        st.host_bytes += bytes;
        st.line_err += errs;
        H->unlock();
    }
}

/* ------------------------------------------------------------ air */

static void drop_frame(void)
{
    kiss_done(&kin);
    H->lock();
    st.dropped++;
    H->unlock();
}

static size_t tx_fill(int16_t *buf, size_t n, void *ctx)
{
    (void)ctx;
    return afsk_mod_fill(&mod, buf, n);
}

/* The host's frame on the air, then back to RX. */
static void transmit(void)
{
    bool sent;

    if (rx_only || !H->tx_allowed()
        || !ax25_tx_sane(kiss_frame(&kin), kiss_frame_len(&kin))
        || !afsk_mod_start(&mod, kiss_frame(&kin), kiss_frame_len(&kin),
                           kin.flags, KISS_TX_AMP)) {
        drop_frame();
        return;
    }
    kiss_done(&kin);

    H->lock();
    st.sending = true;
    H->unlock();
    H->redraw();

    sent = H->tx(tx_fill, NULL);

    H->lock();
    st.sending = false;
    if (sent)
        st.tx++;
    else
        st.dropped++;
    H->unlock();
    H->redraw();
}

static void demodulate(const int16_t *s, size_t n)
{
    uint32_t now = H->ticks_ms();

    for (size_t i = 0; i < n; i++) {
        dec_acc += s[i];
        if (++dec_n == KISS_DECIM) {
            /* 12-bit scale, as the UV-K5 ADC gave it. */
            int32_t v = (dec_acc / (int32_t)KISS_DECIM) >> 4;

            if (v > 2047)
                v = 2047;
            if (v < -2048)
                v = -2048;
            afsk_demod_push(&dem, v + 2048, now);
            dec_acc = 0;
            dec_n = 0;
        }
    }
}

/* Channel access, once a slot: p-persistence on a clear channel. */
static void access_slot(void)
{
    bool bz = afsk_demod_busy(&dem);

    if (!kin.ready) {
        busy_slots = 0;
        return;
    }
    if (bz && ++busy_slots < BUSY_MAX)
        return;
    busy_slots = 0;
    if (!bz && (uint32_t)(rand() & 255) <= kin.persist)
        transmit();
}

/* ------------------------------------------------------------ RTX */

static void rx_start(void)
{
    afsk_demod_init(&dem, heard, NULL);
    kiss_init(&kin);
    dec_acc = 0;
    dec_n = 0;
    slot_start = H->ticks_ms();
    busy_slots = 0;
}

static void rx_stop(void)
{
    link_set(false);
}

static void rx_samples(const int16_t *s, size_t n)
{
    demodulate(s, n);
}

static void rx_poll(void)
{
    link_set(true);
    poll_host();
    if (H->ticks_ms() - slot_start >= SLOT_MS) {
        slot_start = H->ticks_ms();
        access_slot();
    }
}

static bool busy(void)
{
    return afsk_demod_busy(&dem) || st.sending;
}

/* ------------------------------------------------------------ UI */

static void send_test(void)
{
    static const char info[] = ">C62 KISS TNC test";
    uint8_t f[16 + sizeof(info) - 1];
    const char *dst = "APZK1";
    const char *callsign = H->callsign();
    size_t i;

    memset(f, ' ' << 1, 14);
    for (i = 0; i < 6 && dst[i] != '\0'; i++)
        f[i] = (uint8_t)(dst[i] << 1);
    f[6] = 0x60;
    if (callsign == NULL || callsign[0] == '\0')
        callsign = "NOCALL";
    for (i = 0; i < 6 && callsign[i] != '\0' && callsign[i] != ' '
                && callsign[i] != '-';
         i++) {
        char c = callsign[i];

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        f[7 + i] = (uint8_t)(c << 1);
    }
    f[13] = 0x61;
    f[14] = 0x03;
    f[15] = 0xF0;
    memcpy(f + 16, info, sizeof(info) - 1);
    to_host(f, sizeof(f));
}

static void draw(void)
{
    const uint8_t big = OAPP_FONT_8PT;
    const uint8_t small = OAPP_FONT_6PT;
    const int16_t lh = H->font_height(big);
    const uint32_t white = oapp_theme(OAPP_THEME_TEXT);
    const uint32_t grey = oapp_theme(OAPP_THEME_SOFT);
    const uint32_t warn = oapp_theme(OAPP_THEME_WARN);
    status_t s;
    char a[28], b[16];
    int16_t y;

    H->lock();
    s = st;
    H->unlock();

    H->clear();
    if (s.sending)
        y = H->title("KISS TNC", "TX", oapp_theme(OAPP_THEME_BAD));
    else
        y = H->title("KISS TNC", "SER", oapp_theme(OAPP_THEME_GOOD));

    y = (int16_t)(y + 1 + H->font_ascent(big));
    snprintf(a, sizeof(a), "RX %lu", (unsigned long)(s.rx % 100000u));
    snprintf(b, sizeof(b), "TX %lu", (unsigned long)(s.tx % 100000u));
    ui_left(y, big, white, a);
    ui_right(y, big, white, b);
    y = (int16_t)(y + lh);
    if (s.call[0] != '\0') {
        snprintf(b, sizeof(b), "%d dBm", (int)s.rssi);
        ui_left(y, big, white, s.call);
        ui_right(y, big, grey, b);
    } else {
        ui_left(y, big, grey, "Nothing heard yet");
    }
    y = (int16_t)(y + lh);
    if (rx_only)
        ui_left(y, big, warn, "RX only");
    if (s.dropped != 0) {
        snprintf(b, sizeof(b), "Not sent %lu",
                 (unsigned long)(s.dropped % 10000u));
        ui_right(y, big, warn, b);
    }
    y = (int16_t)(y + lh);
    if (s.host_bytes == 0)
        snprintf(a, sizeof(a), "%lu Bd  host: nothing yet",
                 (unsigned long)bauds[baud_sel]);
    else
        snprintf(a, sizeof(a), "%lu Bd  host: %lu B",
                 (unsigned long)bauds[baud_sel],
                 (unsigned long)(s.host_bytes % 10000000u));
    ui_left(y, small, grey, a);
    if (s.line_err != 0) {
        snprintf(b, sizeof(b), "err %lu", (unsigned long)(s.line_err % 10000u));
        ui_right(y, small, warn, b);
    }

    ui_footer(NULL, "2:test 3:RX only 4:baud");
}

static void key(uint32_t keys, bool long_press)
{
    if (long_press)
        return;
    if (keys & OAPP_KEY_2)
        send_test();
    else if (keys & OAPP_KEY_3)
        rx_only = !rx_only;
    else if (keys & OAPP_KEY_4)
        baud_sel =
            (uint8_t)((baud_sel + 1u) % (sizeof(bauds) / sizeof(bauds[0])));
    H->redraw();
}

int app_init(const oapp_host_t *host)
{
    H = host;
    memset(&st, 0, sizeof(st));
    link_open = false;
    baud_set = 0xFFu;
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

OAPP_DECLARE("KISS TNC", "1.0", OAPP_F_RX | OAPP_F_TX | OAPP_F_SERIAL, &ops);
