/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/sonde_rx.h"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "protocols/sonde/decm20.h"
#include "protocols/sonde/sonde_frame.h"
#include <pthread.h>
#include <string.h>

/* 10 ms halves at 48 kHz. */
#define SONDE_HALF 480
/* The UI shows the sonde as heard for this long after a frame. */
#define SONDE_ACTIVE_MS 3000

#if defined(PLATFORM_C62)
#define SONDE_RAM __attribute__((section(".psram_section")))
#else
#define SONDE_RAM
#endif

static stream_sample_t bb_buf[2 * SONDE_HALF] SONDE_RAM;
static decm20_t dec SONDE_RAM;
static sondeStatus_t st SONDE_RAM;

static pthread_mutex_t st_mutex = PTHREAD_MUTEX_INITIALIZER;
static pathId bb_path = -1;
static streamId bb_id = -1;
static bool start_rx;
static volatile bool serial_on;
static bool link_open; /* serial link given to the frames (RTX thread) */

__attribute__((weak)) void sonde_serial_write(const uint8_t *buf, size_t len)
{
    (void)buf;
    (void)len;
}

__attribute__((weak)) void sonde_serial_open(bool open)
{
    (void)open;
}

/* The link follows the serial switch while the mode runs, closed after. */
static void link_set(bool open)
{
    if (open == link_open)
        return;
    link_open = open;
    sonde_serial_open(open);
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
    bb_id = audioStream_start(bb_path, bb_buf, 2 * SONDE_HALF,
                              DECM20_SAMPLE_RATE,
                              STREAM_INPUT | BUF_CIRC_DOUBLE);
    if (bb_id < 0) {
        audioPath_release(bb_path);
        bb_path = -1;
        return;
    }
    radio_enableRx();
    start_rx = false;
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

    pthread_mutex_lock(&st_mutex);
    st.info = info;
    st.frames++;
    if (send)
        st.sent++;
    st.last = getTick();
    pthread_mutex_unlock(&st_mutex);

    if (send)
        sonde_serial_write(pkt, sizeof(pkt));
}

static void decode(const stream_sample_t *s, size_t n)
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

void sonde_rx_begin(void)
{
    memset(bb_buf, 0, sizeof(bb_buf));
    decm20_init(&dec);
    start_rx = true;
}

void sonde_rx_end(void)
{
    start_rx = false;
    link_set(false);
    stop_stream();
    radio_disableRtx();
    platform_ledOff(GREEN);
}

void sonde_rx_update(rtxStatus_t *status)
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

    link_set(serial_on);
    if (start_rx || bb_id < 0)
        open_rx();
    if (bb_id < 0 || audioPath_getStatus(bb_path) != PATH_OPEN) {
        sleepFor(0, 10);
        return;
    }

    block = inputStream_getData(bb_id);
    if (block.data == NULL)
        sleepFor(0, 10);
    else
        decode(block.data, block.len);

    if (sonde_rx_active())
        platform_ledOn(GREEN);
    else
        platform_ledOff(GREEN);
    sleepFor(0, 1);
}

bool sonde_rx_active(void)
{
    long long last;

    pthread_mutex_lock(&st_mutex);
    last = st.last;
    pthread_mutex_unlock(&st_mutex);
    return last != 0 && (getTick() - last) < SONDE_ACTIVE_MS;
}

void sonde_rx_get(sondeStatus_t *out)
{
    pthread_mutex_lock(&st_mutex);
    *out = st;
    pthread_mutex_unlock(&st_mutex);
}

void sonde_rx_clear(void)
{
    pthread_mutex_lock(&st_mutex);
    memset(&st, 0, sizeof(st));
    pthread_mutex_unlock(&st_mutex);
}

void sonde_rx_setSerial(bool on)
{
    serial_on = on;
}

bool sonde_rx_serial(void)
{
    return serial_on;
}
