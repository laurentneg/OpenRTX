/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * End of a digital transmission (dv_io.c over the real dv_link.c), with
 * the audio streams, the radio and the clock simulated. Every PTT release
 * must bring the radio back to receive:
 *
 * - NXDN 12.5 kHz in dual watch: on release the configuration switches
 *   back to the receive side, here a 6.25 kHz NXDN channel. That used to
 *   reset the engine while it was closing: the end request was lost and
 *   the radio stayed keyed (red LED on, PTT ignored) until power-off.
 * - an engine that never reports its end, or a stalled output stream:
 *   the guard switches the transmitter off.
 */

#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <cstring>
#include <pthread.h>
#include <unistd.h>

extern "C" {
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/dsp.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "rtx/dv_io.h"
#include "rtx/dv_link.h"
}

/* --- Simulated platform -------------------------------------------- */

static std::atomic<long long> now_ms{1000};
static pthread_t main_thread;
static bool ptt;
static bool red_led;
static bool keyed;
static bool stalled;           /* the TX stream gives no idle buffer */
static int16_t idle_buf[1024];
static streamId next_id;

extern "C" long long getTick()
{
    return now_ms.load();
}

extern "C" void sleepFor(unsigned int seconds, unsigned int mseconds)
{
    if (pthread_equal(pthread_self(), main_thread))
        now_ms += (long long) seconds * 1000 + mseconds;
    else
        usleep(200);
}

extern "C" int16_t dsp_dcBlockFilter(struct dcBlock *dcb, int16_t sample)
{
    (void) dcb;
    return sample;
}

extern "C" bool dv_io_test_can_encode(int kind)
{
    (void) kind;
    return true;
}

extern "C" int dv_io_test_prepare_imbe_vw(void)
{
    return 0;
}

extern "C" pathId audioPath_request(enum AudioSource source,
                                    enum AudioSink sink,
                                    enum AudioPriority prio)
{
    (void) source;
    (void) sink;
    (void) prio;
    return 1;
}

extern "C" enum PathStatus audioPath_getStatus(const pathId id)
{
    (void) id;
    return PATH_OPEN;
}

extern "C" void audioPath_release(const pathId id)
{
    (void) id;
}

extern "C" streamId audioStream_start(const pathId path,
                                      stream_sample_t *const buf,
                                      const size_t length,
                                      const uint32_t sampleRate,
                                      const uint8_t mode)
{
    (void) path;
    (void) buf;
    (void) length;
    (void) sampleRate;
    (void) mode;
    return next_id++;
}

extern "C" void audioStream_terminate(const streamId id)
{
    (void) id;
}

extern "C" dataBlock_t inputStream_getData(streamId id)
{
    (void) id;
    /* Receive: one 20 ms half of nothing */
    now_ms += 20;
    dataBlock_t b = { NULL, 0 };
    return b;
}

extern "C" stream_sample_t *outputStream_getIdleBuffer(const streamId id)
{
    (void) id;
    return stalled ? NULL : idle_buf;
}

extern "C" bool outputStream_sync(const streamId id, const bool bufChanged)
{
    (void) id;
    (void) bufChanged;
    now_ms += 20;      /* a TX half is 20 ms */
    return true;
}

extern "C" void radio_enableRx()
{
    keyed = false;
}

extern "C" void radio_enableTx()
{
    keyed = true;
}

extern "C" void radio_disableRtx()
{
    keyed = false;
}

extern "C" bool platform_getPttStatus()
{
    return ptt;
}

extern "C" void platform_ledOn(led_t led)
{
    if (led == RED)
        red_led = true;
}

extern "C" void platform_ledOff(led_t led)
{
    if (led == RED)
        red_led = false;
}

extern "C" void platform_beepStart(uint16_t freq)
{
    (void) freq;
}

extern "C" void platform_beepStop()
{
}

/* --- Helpers -------------------------------------------------------- */

static rtxStatus_t st;

static void setup(int kind, uint8_t nxdn96)
{
    main_thread = pthread_self();
    memset(&st, 0, sizeof(st));
    st.opStatus = RX;
    st.dv.nxdn_96 = nxdn96;
    st.dv.nxdn_src = 100;
    st.dv.nxdn_dst = 200;
    st.dv.nxdn_ran = 1;
    ptt = false;
    stalled = false;
    dv_io_begin(kind);
    for (int i = 0; i < 5; i++)
        dv_io_update(&st);
}

/* Runs until the radio leaves TX; the ms it took, or -1 past limit_ms */
static long long run_until_rx(long long limit_ms)
{
    long long t0 = getTick();

    while (getTick() - t0 < limit_ms) {
        dv_io_update(&st);
        if (st.opStatus != TX)
            return getTick() - t0;
    }
    return -1;
}

static void key_and_talk(long long ms)
{
    ptt = true;
    dv_io_update(&st);
    REQUIRE(st.opStatus == TX);
    REQUIRE(keyed);
    long long t0 = getTick();
    while (getTick() - t0 < ms)
        dv_io_update(&st);
    REQUIRE(st.opStatus == TX);
}

/* --- Tests ---------------------------------------------------------- */

TEST_CASE("NXDN 12.5 kHz transmission ends on PTT release", "[dv][tx]")
{
    setup(DV_KIND_NXDN, 0x40);
    key_and_talk(1000);
    ptt = false;
    long long t = run_until_rx(5000);
    REQUIRE(t >= 0);
    REQUIRE(t < 1000);
    REQUIRE(!red_led);
    dv_io_end();
}

TEST_CASE("NXDN 12.5 kHz in dual watch, 6.25 kHz on the other side: "
          "the transmission ends", "[dv][tx]")
{
    setup(DV_KIND_NXDN, 0x40);
    key_and_talk(1000);
    /* PTT released: the receive side's configuration comes back */
    ptt = false;
    dv_io_update(&st);
    st.dv.nxdn_96 = 0;
    long long t = run_until_rx(10000);
    REQUIRE(t >= 0);
    REQUIRE(t < 1000);
    REQUIRE(!red_led);
    /* Back in RX at the other side's rate, and PTT works again */
    for (int i = 0; i < 5; i++)
        dv_io_update(&st);
    REQUIRE(st.opStatus == RX);
    key_and_talk(500);
    ptt = false;
    t = run_until_rx(5000);
    REQUIRE(t >= 0);
    REQUIRE(t < 1000);
    dv_io_end();
}

TEST_CASE("NXDN 6.25 kHz in dual watch, 12.5 kHz on the other side: "
          "the transmission ends", "[dv][tx]")
{
    setup(DV_KIND_NXDN, 0x00);
    key_and_talk(1000);
    ptt = false;
    dv_io_update(&st);
    st.dv.nxdn_96 = 0x40;
    long long t = run_until_rx(10000);
    REQUIRE(t >= 0);
    REQUIRE(t < 1000);
    REQUIRE(!red_led);
    dv_io_end();
}

TEST_CASE("The end of a call is reported from PTT release to receive",
          "[dv][tx]")
{
    /* rtx.cpp keeps a new configuration waiting for that time */
    const int kinds[] = { DV_KIND_DSTAR, DV_KIND_DPMR, DV_KIND_YSF,
                          DV_KIND_P25, DV_KIND_NXDN };

    for (int k : kinds) {
        INFO("kind " << k);
        setup(k, 0);
        REQUIRE(!dv_io_ending());
        key_and_talk(500);
        REQUIRE(!dv_io_ending());
        ptt = false;
        REQUIRE(dv_io_ending());
        dv_io_update(&st);
        /* PTT pressed again too early: this call still ends first */
        ptt = true;
        REQUIRE(dv_io_ending());
        ptt = false;
        REQUIRE(run_until_rx(5000) >= 0);
        REQUIRE(!dv_io_ending());
        dv_io_end();
        REQUIRE(!dv_io_ending());
    }
}

TEST_CASE("Stalled transmit stream: the guard switches the transmitter off",
          "[dv][tx]")
{
    setup(DV_KIND_NXDN, 0x40);
    key_and_talk(1000);
    ptt = false;
    dv_io_update(&st);
    stalled = true;
    long long t = run_until_rx(10000);
    REQUIRE(t >= 3000);
    REQUIRE(t < 4000);
    REQUIRE(!red_led);
    stalled = false;
    for (int i = 0; i < 5; i++)
        dv_io_update(&st);
    REQUIRE(st.opStatus == RX);
    key_and_talk(300);
    ptt = false;
    t = run_until_rx(5000);
    REQUIRE(t >= 0);
    REQUIRE(t < 1000);
    dv_io_end();
}

TEST_CASE("D-STAR, dPMR, C4FM and P25 transmissions end on PTT release",
          "[dv][tx]")
{
    const int kinds[] = { DV_KIND_DSTAR, DV_KIND_DPMR, DV_KIND_YSF,
                          DV_KIND_P25 };

    for (int k : kinds) {
        INFO("kind " << k);
        setup(k, 0);
        key_and_talk(1000);
        ptt = false;
        long long t = run_until_rx(5000);
        REQUIRE(t >= 0);
        REQUIRE(t < 1500);
        REQUIRE(!red_led);
        dv_io_end();
    }
}
