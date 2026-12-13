/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * KISS TNC, after App/apps/kisstnc of the UV-K1/K5 v3 custom firmware
 * (Johan Denoyer F4WAT, Apache-2.0): the same receive, transmit and
 * channel access rules, on the 48 kHz flat discriminator of the C62.
 */

#include "rtx/kiss_tnc.h"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/freq_limits.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "protocols/aprs/afsk1200.h"
#include "protocols/aprs/kiss.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* 10 ms halves at 48 kHz, in and out. */
#define KISS_HALF 480
#define KISS_DECIM (AFSK_TX_RATE / AFSK_RX_RATE) /* 5 */
#define SLOT_BLOCKS 5 /* 50 ms channel access slots, as the K5 */
#define BUSY_MAX 60   /* serve a waiting frame anyway after 3 s */
/*
 * Tone level: the M17 deviation word puts 23000 counts at 2400 Hz; APRS
 * is sent at about 3 kHz, 2800 Hz here.
 */
#define KISS_TX_AMP ((23000 * 2800) / 2400)

#if defined(PLATFORM_C62)
#define KISS_RAM __attribute__((section(".psram_section")))
#else
#define KISS_RAM
#endif

static stream_sample_t bb_buf[2 * KISS_HALF] KISS_RAM;
static stream_sample_t tx_buf[2 * KISS_HALF] KISS_RAM;
static afsk_demod_t dem KISS_RAM;
static afsk_mod_t mod KISS_RAM;
static kiss_rx_t kin KISS_RAM;
static uint8_t enc[2 * AX25_FRAME_MAX + 3] KISS_RAM;
static uint16_t ser[64] KISS_RAM;
static kissStatus_t st KISS_RAM;

static pthread_mutex_t st_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t out_mutex = PTHREAD_MUTEX_INITIALIZER;
static pathId bb_path = -1;
static streamId bb_id = -1;
static bool start_rx;
static bool link_open;
static volatile bool rx_only;
/* Cable rate: the host's (APRSdroid: Preferences > TNC > baud rate). */
static const uint32_t bauds[] = { 115200u, 57600u, 38400u, 19200u, 9600u };
static volatile uint8_t baud_sel;
static uint8_t baud_set = 0xFFu;
static unsigned slot_blocks;
static unsigned busy_slots;
static int32_t dec_acc;
static unsigned dec_n;

__attribute__((weak)) void kiss_serial_open(bool open)
{
    (void)open;
}

__attribute__((weak)) size_t kiss_serial_read(uint16_t *buf, size_t cap)
{
    (void)buf;
    (void)cap;
    return 0;
}

__attribute__((weak)) void kiss_serial_write(const uint8_t *buf, size_t len)
{
    (void)buf;
    (void)len;
}

__attribute__((weak)) void kiss_serial_baud(uint32_t baud)
{
    (void)baud;
}

/* A frame to the host, as one KISS data frame. */
static void to_host(const uint8_t *f, uint16_t n)
{
    size_t len;

    pthread_mutex_lock(&out_mutex);
    len = kiss_encode(f, n, enc, sizeof(enc));
    if (len > 0)
        kiss_serial_write(enc, len);
    pthread_mutex_unlock(&out_mutex);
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
    (void)ctx;
    to_host(f, n);
    pthread_mutex_lock(&st_mutex);
    st.rx++;
    if (n >= 14)
        call_of(f + 7, st.call);
    st.rssi = (int16_t)radio_getRssi();
    pthread_mutex_unlock(&st_mutex);
}

static void stop_stream(void)
{
    if (bb_id >= 0)
        audioStream_terminate(bb_id);
    if (bb_path >= 0)
        audioPath_release(bb_path);
    bb_id = -1;
    bb_path = -1;
}

static void open_rx(void)
{
    stop_stream();
    bb_path = audioPath_request(SOURCE_RTX, SINK_MCU, PRIO_RX);
    if (bb_path < 0)
        return;
    bb_id = audioStream_start(bb_path, bb_buf, 2 * KISS_HALF, AFSK_TX_RATE,
                              STREAM_INPUT | BUF_CIRC_DOUBLE);
    if (bb_id < 0) {
        audioPath_release(bb_path);
        bb_path = -1;
        return;
    }
    radio_enableRx();
    start_rx = false;
}

static void link_set(bool open)
{
    if (open == link_open) {
        /* A rate chosen on the screen meanwhile. */
        if (open && baud_set != baud_sel) {
            baud_set = baud_sel;
            kiss_serial_baud(bauds[baud_set]);
        }
        return;
    }
    link_open = open;
    kiss_serial_open(open);
    if (open) {
        baud_set = baud_sel;
        kiss_serial_baud(bauds[baud_set]);
    } else {
        baud_set = 0xFFu;
    }
}

static void drop_frame(void)
{
    kiss_done(&kin);
    pthread_mutex_lock(&st_mutex);
    st.dropped++;
    pthread_mutex_unlock(&st_mutex);
}

/* Fill one half of the TX ring; the end of the burst is padded with 0. */
static bool fill_half(stream_sample_t *half)
{
    size_t n = afsk_mod_fill(&mod, half, KISS_HALF);

    if (n < KISS_HALF)
        memset(half + n, 0, (KISS_HALF - n) * sizeof(*half));
    return n > 0;
}

/* The host's frame on the air, then back to RX. */
static void transmit(rtxStatus_t *status)
{
    pathId path;
    streamId id;
    stream_sample_t *idle;
    bool more;

    if (rx_only || status->txDisable != 0
        || !freq_tx_permitted(status->txFrequency, false)
        || !ax25_tx_sane(kiss_frame(&kin), kiss_frame_len(&kin))
        || !afsk_mod_start(&mod, kiss_frame(&kin), kiss_frame_len(&kin),
                           kin.flags, KISS_TX_AMP)) {
        drop_frame();
        return;
    }
    kiss_done(&kin);

    pthread_mutex_lock(&st_mutex);
    st.sending = true;
    pthread_mutex_unlock(&st_mutex);

    stop_stream();
    radio_disableRtx();
    radio_enableTx();
    status->opStatus = TX;

    path = audioPath_request(SOURCE_MCU, SINK_RTX, PRIO_TX);
    if (path >= 0) {
        memset(tx_buf, 0, sizeof(tx_buf));
        id = audioStream_start(path, tx_buf, 2 * KISS_HALF, AFSK_TX_RATE,
                               STREAM_OUTPUT | BUF_CIRC_DOUBLE);
        if (id >= 0) {
            /* The first half before the DMA plays it, as dv_io. */
            idle = outputStream_getIdleBuffer(id);
            more = idle != NULL && fill_half(idle);
            if (idle != NULL)
                outputStream_sync(id, true);
            while (more) {
                idle = outputStream_getIdleBuffer(id);
                if (idle == NULL)
                    break;
                more = fill_half(idle);
                outputStream_sync(id, true);
            }
            audioStream_stop(id);
        }
        audioPath_release(path);
    }

    radio_disableRtx();
    status->opStatus = RX;
    start_rx = true;

    pthread_mutex_lock(&st_mutex);
    st.sending = false;
    st.tx++;
    pthread_mutex_unlock(&st_mutex);
}

static void poll_host(void)
{
    size_t n;
    uint32_t bytes = 0, errs = 0;

    while ((n = kiss_serial_read(ser, sizeof(ser) / sizeof(ser[0]))) > 0) {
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
        pthread_mutex_lock(&st_mutex);
        st.host_bytes += bytes;
        st.line_err += errs;
        pthread_mutex_unlock(&st_mutex);
    }
}

static void demodulate(const stream_sample_t *s, size_t n)
{
    uint32_t now = (uint32_t)getTick();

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
static void access_slot(rtxStatus_t *status)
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
        transmit(status);
}

void kiss_tnc_begin(void)
{
    memset(bb_buf, 0, sizeof(bb_buf));
    afsk_demod_init(&dem, heard, NULL);
    kiss_init(&kin);
    dec_acc = 0;
    dec_n = 0;
    slot_blocks = 0;
    busy_slots = 0;
    start_rx = true;
}

void kiss_tnc_end(void)
{
    start_rx = false;
    link_set(false);
    stop_stream();
    radio_disableRtx();
    platform_ledOff(GREEN);
}

void kiss_tnc_update(rtxStatus_t *status)
{
    dataBlock_t block;

    if (status == NULL)
        return;

    if (status->opStatus == OFF) {
        radio_disableRtx();
        if (start_rx) {
            status->opStatus = RX;
            return;
        }
        sleepFor(0, 30);
        return;
    }

    link_set(true);
    poll_host();
    if (start_rx || bb_id < 0)
        open_rx();
    if (bb_id < 0 || audioPath_getStatus(bb_path) != PATH_OPEN) {
        sleepFor(0, 10);
        return;
    }

    block = inputStream_getData(bb_id);
    if (block.data == NULL) {
        sleepFor(0, 10);
        return;
    }
    demodulate(block.data, block.len);

    if (afsk_demod_busy(&dem))
        platform_ledOn(GREEN);
    else
        platform_ledOff(GREEN);

    if (++slot_blocks >= SLOT_BLOCKS) {
        slot_blocks = 0;
        access_slot(status);
    }
}

bool kiss_tnc_busy(void)
{
    return afsk_demod_busy(&dem) || st.sending;
}

void kiss_tnc_get(kissStatus_t *out)
{
    pthread_mutex_lock(&st_mutex);
    *out = st;
    pthread_mutex_unlock(&st_mutex);
}

void kiss_tnc_clear(void)
{
    pthread_mutex_lock(&st_mutex);
    memset(&st, 0, sizeof(st));
    pthread_mutex_unlock(&st_mutex);
}

void kiss_tnc_setRxOnly(bool on)
{
    rx_only = on;
}

void kiss_tnc_nextBaud(void)
{
    baud_sel = (uint8_t)((baud_sel + 1u) % (sizeof(bauds) / sizeof(bauds[0])));
}

uint32_t kiss_tnc_baud(void)
{
    return bauds[baud_sel];
}

bool kiss_tnc_rxOnly(void)
{
    return rx_only;
}

void kiss_tnc_sendTest(const char *callsign)
{
    static const char info[] = ">C62 KISS TNC test";
    uint8_t f[16 + sizeof(info) - 1];
    const char *dst = "APZK1";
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
