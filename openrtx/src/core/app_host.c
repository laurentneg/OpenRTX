/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Loadable apps, firmware side (core/app_host.h, apps/openrtx_app.h).
 *
 * The image of the app is copied from its slot to the app RAM and run
 * there. Calls into the app from the RTX thread are made under call_mx,
 * with live set: leaving the app clears live under the same mutex, so
 * once app_host_exit() returns no thread runs app code any more and the
 * RAM can take another image.
 */

#include "core/app_host.h"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/freq_limits.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 10 ms halves at 48 kHz, in and out. */
#define HALF 480
/* Periodic redraw of the app screen. */
#define REDRAW_MS 250
/* Largest RX offset an app may ask for. */
#define OFFSET_MAX 1000000

#if defined(PLATFORM_C62)
#define APP_HOST_RAM __attribute__((section(".psram_section")))
#else
#define APP_HOST_RAM
#endif

static stream_sample_t rx_buf[2 * HALF] APP_HOST_RAM;
static stream_sample_t tx_buf[2 * HALF] APP_HOST_RAM;
static uint8_t chunk[1024] APP_HOST_RAM;

static pthread_mutex_t call_mx = PTHREAD_MUTEX_INITIALIZER; /* app calls */
static pthread_mutex_t app_mx = PTHREAD_MUTEX_INITIALIZER;  /* host->lock */

static const oapp_header_t *hdr; /* in the app RAM while loaded */
static const oapp_ops_t *ops;
static volatile bool live;
static bool rx_started; /* rx_start called, rx_stop not yet (call_mx) */
static bool serial_open;
static uint32_t app_flags;
static char app_name[OAPP_NAME_LEN + 1];
static const char *last_error = "";

/* UI thread */
static volatile bool redraw_asked;
static uint32_t last_redraw;
static bool offset_pending;
static int32_t offset_value;
static int32_t offset_now;

/* RTX thread */
static pathId bb_path = -1;
static streamId bb_id = -1;
static bool start_rx;
static rtxStatus_t *cur_status; /* during rx_poll, for tx() */
static volatile bool tx_ok;

static oapp_host_t host;

/* ------------------------------------------------------------ CRC-32 */

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

/* ------------------------------------------------------------ slots */

static void copy_text(char *dst, const char *src, size_t len)
{
    size_t i;

    for (i = 0; i < len && src[i] != '\0'; i++) {
        char c = src[i];

        dst[i] = (c >= 32 && c < 127) ? c : '?';
    }
    dst[i] = '\0';
}

static bool header_ok(const oapp_header_t *h)
{
    if (h->magic != OAPP_MAGIC || h->abi != OAPP_ABI)
        return false;
    if (h->hdr_size < sizeof(oapp_header_t))
        return false;
    if (h->image_size < sizeof(oapp_header_t) || h->image_size > OAPP_SLOT_SIZE)
        return false;
    if (h->load_addr != OAPP_RAM_BASE)
        return false;
    if (h->bss_start < OAPP_RAM_BASE + h->image_size
        || h->bss_end < h->bss_start
        || h->bss_end > OAPP_RAM_BASE + OAPP_RAM_SIZE)
        return false;
    if ((uint32_t)(uintptr_t)h->ops < OAPP_RAM_BASE + sizeof(oapp_header_t)
        || (uint32_t)(uintptr_t)h->ops >= OAPP_RAM_BASE + h->image_size)
        return false;
    return h->min_host_minor <= OAPP_HOST_MINOR;
}

bool app_host_check(uint8_t slot, appInfo_t *info)
{
    oapp_header_t h;
    uint32_t crc = 0, off;

    if (slot >= OAPP_SLOTS)
        return false;
    if (app_port_read(slot, 0, &h, sizeof(h)) != 0 || !header_ok(&h))
        return false;

    /* The CRC is over the image with its own field read as zero. */
    for (off = 0; off < h.image_size;) {
        size_t n = h.image_size - off;

        if (n > sizeof(chunk))
            n = sizeof(chunk);
        if (app_port_read(slot, off, chunk, n) != 0)
            return false;
        if (off == 0)
            memset(chunk + OAPP_HDR_CRC_OFFSET, 0, 4);
        crc = crc32_update(crc, chunk, n);
        off += (uint32_t)n;
    }
    if (crc != h.crc32)
        return false;

    if (info != NULL) {
        info->slot = slot;
        info->flags = h.flags;
        info->size = h.image_size;
        copy_text(info->name, h.name, OAPP_NAME_LEN);
        copy_text(info->version, h.version, OAPP_VER_LEN);
        if (info->name[0] == '\0')
            snprintf(info->name, sizeof(info->name), "App %u",
                     (unsigned)slot + 1u);
    }
    return true;
}

uint8_t app_host_scan(appInfo_t *out, uint8_t max)
{
    uint8_t n = 0;

    for (uint8_t s = 0; s < OAPP_SLOTS && n < max; s++)
        if (app_host_check(s, &out[n]))
            n++;
    return n;
}

/* ------------------------------------------------------------ services */

static uint32_t h_ticks(void)
{
    return (uint32_t)getTick();
}

static void h_sleep(uint32_t ms)
{
    sleepFor(ms / 1000u, ms % 1000u);
}

static int h_vsnprintf(char *buf, size_t len, const char *fmt, va_list ap)
{
    return vsnprintf(buf, len, fmt, ap);
}

static void *h_memcpy(void *d, const void *s, size_t n)
{
    return memcpy(d, s, n);
}

static void *h_memset(void *d, int c, size_t n)
{
    return memset(d, c, n);
}

static void *h_memmove(void *d, const void *s, size_t n)
{
    return memmove(d, s, n);
}

static int h_rand(void)
{
    return rand();
}

static void h_lock(void)
{
    pthread_mutex_lock(&app_mx);
}

static void h_unlock(void)
{
    pthread_mutex_unlock(&app_mx);
}

static void h_log(const char *text)
{
    if (!serial_open)
        printf("app %s: %s\n", app_name, text);
}

static void h_set_offset(int32_t hz)
{
    if (hz > OFFSET_MAX)
        hz = OFFSET_MAX;
    if (hz < -OFFSET_MAX)
        hz = -OFFSET_MAX;
    if (hz == offset_now)
        return;
    offset_now = hz;
    offset_value = hz;
    offset_pending = true;
}

static int32_t h_offset(void)
{
    return offset_now;
}

static int16_t h_rssi(void)
{
    return (int16_t)rtx_getRssi();
}

static void h_led(uint8_t led, bool on)
{
    led_t l = (led == OAPP_LED_RED) ? RED : GREEN;

    if (on)
        platform_ledOn(l);
    else
        platform_ledOff(l);
}

static bool h_tx_allowed(void)
{
    return (app_flags & OAPP_F_TX) && tx_ok;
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
    bb_id = audioStream_start(bb_path, rx_buf, 2 * HALF, OAPP_RATE,
                              STREAM_INPUT | BUF_CIRC_DOUBLE);
    if (bb_id < 0) {
        audioPath_release(bb_path);
        bb_path = -1;
        return;
    }
    radio_enableRx();
    start_rx = false;
}

/* One half of the TX ring; false once the app has no more. */
static bool fill_half(oapp_tx_fill_t fill, void *ctx, stream_sample_t *half,
                      bool *more)
{
    size_t n = 0;

    if (*more) {
        n = fill(half, HALF, ctx);
        if (n > HALF)
            n = HALF;
    }
    if (n < HALF) {
        memset(half + n, 0, (HALF - n) * sizeof(*half));
        if (!*more)
            return false; /* the silent tail half is queued: done */
        *more = false;
    }
    return true;
}

static bool h_tx(oapp_tx_fill_t fill, void *ctx)
{
    rtxStatus_t *status = cur_status;
    pathId path;
    streamId id;
    stream_sample_t *idle;
    bool more = true;

    if (status == NULL || fill == NULL || !(app_flags & OAPP_F_TX))
        return false;
    if (status->txDisable != 0
        || !freq_tx_permitted(status->txFrequency, false))
        return false;

    stop_stream();
    radio_disableRtx();
    radio_enableTx();
    status->opStatus = TX;

    path = audioPath_request(SOURCE_MCU, SINK_RTX, PRIO_TX);
    if (path >= 0) {
        memset(tx_buf, 0, sizeof(tx_buf));
        id = audioStream_start(path, tx_buf, 2 * HALF, OAPP_RATE,
                               STREAM_OUTPUT | BUF_CIRC_DOUBLE);
        if (id >= 0) {
            /* The first half before the DMA plays it, as dv_io. */
            idle = outputStream_getIdleBuffer(id);
            if (idle != NULL && fill_half(fill, ctx, idle, &more)) {
                outputStream_sync(id, true);
                for (;;) {
                    idle = outputStream_getIdleBuffer(id);
                    if (idle == NULL || !fill_half(fill, ctx, idle, &more))
                        break;
                    outputStream_sync(id, true);
                }
            }
            audioStream_stop(id);
        }
        audioPath_release(path);
    }

    radio_disableRtx();
    status->opStatus = RX;
    start_rx = true;
    return true;
}

static bool h_serial_open(uint32_t baud, bool rx)
{
    if (!(app_flags & OAPP_F_SERIAL))
        return false;
    if (serial_open)
        app_port_serialClose();
    serial_open = app_port_serialOpen(baud, rx);
    return serial_open;
}

static void h_serial_close(void)
{
    if (!serial_open)
        return;
    serial_open = false;
    app_port_serialClose();
}

static void h_serial_baud(uint32_t baud)
{
    if (serial_open)
        app_port_serialBaud(baud);
}

static size_t h_serial_read(uint16_t *buf, size_t cap)
{
    return serial_open ? app_port_serialRead(buf, cap) : 0;
}

static void h_serial_write(const uint8_t *buf, size_t len)
{
    if (serial_open)
        app_port_serialWrite(buf, len);
}

static void build_host(void)
{
    memset(&host, 0, sizeof(host));
    host.abi = OAPP_ABI;
    host.minor = OAPP_HOST_MINOR;
    host.size = sizeof(host);
    host.ticks_ms = h_ticks;
    host.sleep_ms = h_sleep;
    host.vsnprintf = h_vsnprintf;
    host.memcpy = h_memcpy;
    host.memset = h_memset;
    host.memmove = h_memmove;
    host.rand = h_rand;
    host.lock = h_lock;
    host.unlock = h_unlock;
    host.log = h_log;
    host.rx_offset = h_offset;
    host.set_rx_offset = h_set_offset;
    host.rssi = h_rssi;
    host.led = h_led;
    host.tx = h_tx;
    host.tx_allowed = h_tx_allowed;
    host.serial_open = h_serial_open;
    host.serial_close = h_serial_close;
    host.serial_baud = h_serial_baud;
    host.serial_read = h_serial_read;
    host.serial_write = h_serial_write;
    app_ui_services(&host); /* screen, frequency, callsign, redraw */
}

/* ------------------------------------------------------------ launch */

/* An ops callback exists in the app's build of oapp_ops_t. */
#define HAS(f)                                                            \
    (ops != NULL && ops->size >= offsetof(oapp_ops_t, f) + sizeof(ops->f) \
     && ops->f != NULL)

static void unload_locked(void)
{
    if (live && rx_started && HAS(rx_stop))
        ops->rx_stop();
    rx_started = false;
    live = false;
}

bool app_host_launch(uint8_t slot)
{
    uint8_t *ram = app_port_ram();
    const oapp_header_t *h = (const oapp_header_t *)ram;
    appInfo_t info;

    app_host_exit();
    last_error = "";
    if (!app_host_check(slot, &info)) {
        last_error = "App damaged";
        return false;
    }

    pthread_mutex_lock(&call_mx);
    if (app_port_read(slot, 0, ram, info.size) != 0) {
        pthread_mutex_unlock(&call_mx);
        last_error = "Flash read error";
        return false;
    }
    /* Check again what landed in RAM (the slot could change meanwhile). */
    {
        uint32_t want = h->crc32;
        bool ok;

        memset(ram + OAPP_HDR_CRC_OFFSET, 0, 4);
        ok = header_ok(h) && h->image_size == info.size
          && crc32_update(0, ram, info.size) == want;
        memcpy(ram + OAPP_HDR_CRC_OFFSET, &want, 4);
        if (!ok) {
            pthread_mutex_unlock(&call_mx);
            last_error = "App damaged";
            return false;
        }
    }
    memset(ram + h->bss_start - OAPP_RAM_BASE, 0, h->bss_end - h->bss_start);
    app_port_sync(ram, h->bss_end - OAPP_RAM_BASE);

    hdr = h;
    ops = h->ops;
    app_flags = h->flags;
    snprintf(app_name, sizeof(app_name), "%s", info.name);
    offset_now = 0;
    offset_pending = false;
    tx_ok = false;
    build_host();
    pthread_mutex_unlock(&call_mx);

    if (HAS(init) && ops->init(&host) != 0) {
        last_error = "App refused to start";
        hdr = NULL;
        ops = NULL;
        h_serial_close();
        return false;
    }
    pthread_mutex_lock(&call_mx);
    live = true;
    pthread_mutex_unlock(&call_mx);
    redraw_asked = true;
    return true;
}

void app_host_exit(void)
{
    bool was;

    pthread_mutex_lock(&call_mx);
    was = live;
    unload_locked();
    pthread_mutex_unlock(&call_mx);

    if (was && HAS(exit))
        ops->exit();
    h_serial_close();
    platform_ledOff(GREEN);
    hdr = NULL;
    ops = NULL;
    app_flags = 0;
    offset_now = 0;
    offset_pending = false;
}

bool app_host_running(void)
{
    return live;
}

uint32_t app_host_flags(void)
{
    return live ? app_flags : 0;
}

const char *app_host_name(void)
{
    return app_name;
}

const char *app_host_error(void)
{
    return last_error;
}

/* ------------------------------------------------------------ UI */

void app_host_draw(void)
{
    last_redraw = (uint32_t)getTick();
    redraw_asked = false;
    if (live && HAS(draw))
        ops->draw();
}

void app_host_key(uint32_t keys, bool long_press)
{
    if (live && HAS(key))
        ops->key(keys, long_press);
}

bool app_host_takeOffset(int32_t *hz)
{
    if (!offset_pending)
        return false;
    offset_pending = false;
    *hz = offset_value;
    return true;
}

bool app_host_redrawDue(void)
{
    return live
        && (redraw_asked || (uint32_t)getTick() - last_redraw >= REDRAW_MS);
}

void app_ui_redraw(void)
{
    redraw_asked = true;
}

/* ------------------------------------------------------------ RTX */

void app_host_rxEnable(void)
{
    memset(rx_buf, 0, sizeof(rx_buf));
    start_rx = true;
    pthread_mutex_lock(&call_mx);
    if (live && !rx_started) {
        rx_started = true;
        if (HAS(rx_start))
            ops->rx_start();
    }
    pthread_mutex_unlock(&call_mx);
}

void app_host_rxDisable(void)
{
    pthread_mutex_lock(&call_mx);
    if (live && rx_started && HAS(rx_stop))
        ops->rx_stop();
    rx_started = false;
    pthread_mutex_unlock(&call_mx);
    start_rx = false;
    tx_ok = false;
    stop_stream();
    radio_disableRtx();
    platform_ledOff(GREEN);
}

void app_host_rxUpdate(rtxStatus_t *status)
{
    dataBlock_t block = { NULL, 0 };
    bool busy = false;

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

    tx_ok = status->txDisable == 0
         && freq_tx_permitted(status->txFrequency, false);
    if (start_rx || bb_id < 0)
        open_rx();
    if (bb_id >= 0 && audioPath_getStatus(bb_path) == PATH_OPEN)
        block = inputStream_getData(bb_id);

    pthread_mutex_lock(&call_mx);
    if (live && rx_started) {
        if (block.data != NULL && HAS(rx_samples))
            ops->rx_samples(block.data, block.len);
        cur_status = status;
        if (HAS(rx_poll))
            ops->rx_poll();
        cur_status = NULL;
        busy = HAS(busy) && ops->busy();
    }
    pthread_mutex_unlock(&call_mx);

    if (busy)
        platform_ledOn(GREEN);
    else
        platform_ledOff(GREEN);
    if (block.data == NULL)
        sleepFor(0, 10);
}

bool app_host_busy(void)
{
    bool b = false;

    /* Never wait here: the UI asks while the RTX thread may be in TX. */
    if (pthread_mutex_trylock(&call_mx) == 0) {
        b = live && rx_started && HAS(busy) && ops->busy();
        pthread_mutex_unlock(&call_mx);
    }
    return b;
}
