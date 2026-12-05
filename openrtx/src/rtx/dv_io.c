/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/dv_io.h"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/freq_limits.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "protocols/dv/fsk4.h"
#include "protocols/mbe_codec.h"
#include <string.h>

#define BB_HALF 480
#define MIC_FRAME 160

/*
 * These sample buffers are only touched after PSRAM is up. Keeping
 * them out of SRAM leaves room for Newlib malloc, which needs 8 KB
 * before the radio is allowed to leave reset.
 */
#if defined(PLATFORM_C62)
#define DV_RAM __attribute__((section(".psram_section.mbe")))
#else
#define DV_RAM
#endif

static int kind;
static int rate;
static int start_rx;
static int denied;
static int deny_ticks;

static pathId bb_path = -1;
static streamId bb_id = -1;
static DV_RAM int16_t bb_buf[2 * BB_HALF];

static pathId tx_path = -1;
static streamId tx_id = -1;
static DV_RAM int16_t tx_ring[2 * BB_HALF];
static DV_RAM int16_t tx_chunk[8192];
static size_t tx_len;
static size_t tx_pos;

static pathId mic_path = -1;
static streamId mic_id = -1;
static DV_RAM int16_t mic_buf[2 * MIC_FRAME];
static DV_RAM int16_t mic_acc[MIC_FRAME];

static pathId spk_path = -1;
static streamId spk_id = -1;
static DV_RAM int16_t spk_buf[2 * MIC_FRAME];

static int rate_of(const rtxStatus_t *status)
{
    if (kind == DV_KIND_NXDN)
        return status->dv.nxdn_96 ? 4800 : 2400;
    if (kind == DV_KIND_DPMR)
        return 2400;
    return 4800;
}

static void stop_stream(pathId *path, streamId *id)
{
    if (*id >= 0)
        audioStream_terminate(*id);
    if (*path >= 0)
        audioPath_release(*path);
    *id = -1;
    *path = -1;
}

static void play_pcm(void)
{
    int16_t pcm[MIC_FRAME];
    stream_sample_t *idle;

    if (dv_link_take_pcm(pcm) != 0)
        return;

    if (spk_id < 0) {
        spk_path = audioPath_request(SOURCE_MCU, SINK_SPK, PRIO_RX);
        if (spk_path < 0)
            return;
        memset(spk_buf, 0, sizeof(spk_buf));
        spk_id = audioStream_start(spk_path, spk_buf, 2 * MIC_FRAME, 8000,
                                   STREAM_OUTPUT | BUF_CIRC_DOUBLE);
        if (spk_id < 0) {
            audioPath_release(spk_path);
            spk_path = -1;
            return;
        }
        outputStream_sync(spk_id, false);
    }

    idle = outputStream_getIdleBuffer(spk_id);
    if (idle == NULL)
        return;
    memcpy(idle, pcm, sizeof(pcm));
    outputStream_sync(spk_id, true);
}

static void open_rx(int new_rate)
{
    stop_stream(&bb_path, &bb_id);
    bb_path = audioPath_request(SOURCE_RTX, SINK_MCU, PRIO_RX);
    if (bb_path < 0)
        return;
    bb_id = audioStream_start(bb_path, bb_buf, 2 * BB_HALF, FSK4_RATE,
                              STREAM_INPUT | BUF_CIRC_DOUBLE);
    if (bb_id < 0) {
        audioPath_release(bb_path);
        bb_path = -1;
        return;
    }
    radio_enableRx();
    dv_link_reset(kind, new_rate);
    start_rx = 0;
}

static void open_tx(rtxStatus_t *status)
{
    (void) status;
    stop_stream(&bb_path, &bb_id);
    stop_stream(&spk_path, &spk_id);
    radio_disableRtx();
    dv_link_reset(kind, rate);
    radio_enableTx();

    tx_path = audioPath_request(SOURCE_MCU, SINK_RTX, PRIO_TX);
    if (tx_path < 0)
        return;
    memset(tx_ring, 0, sizeof(tx_ring));
    tx_id = audioStream_start(tx_path, tx_ring, 2 * BB_HALF, FSK4_RATE,
                              STREAM_OUTPUT | BUF_CIRC_DOUBLE);
    if (tx_id < 0) {
        audioPath_release(tx_path);
        tx_path = -1;
        return;
    }
    outputStream_sync(tx_id, false);
    tx_len = 0;
    tx_pos = 0;

    mic_path = audioPath_request(SOURCE_MIC, SINK_MCU, PRIO_TX);
    if (mic_path >= 0) {
        mic_id = audioStream_start(mic_path, mic_buf, 2 * MIC_FRAME, 8000,
                                   STREAM_INPUT | BUF_CIRC_DOUBLE);
        if (mic_id < 0) {
            audioPath_release(mic_path);
            mic_path = -1;
        }
    }
}

static void pump_tx(rtxStatus_t *status)
{
    stream_sample_t *idle;
    const int16_t *mic = NULL;
    size_t filled = 0;

    if (tx_id < 0)
        return;

    idle = outputStream_getIdleBuffer(tx_id);
    if (idle == NULL) {
        sleepFor(0, 5);
        return;
    }

    while (filled < BB_HALF) {
        size_t n;

        if (tx_pos >= tx_len) {
            if (mic_id >= 0) {
                dataBlock_t block = inputStream_getData(mic_id);

                if (block.data != NULL && block.len >= MIC_FRAME) {
                    memcpy(mic_acc, block.data, sizeof(mic_acc));
                    mic = mic_acc;
                }
            }
            tx_len = dv_link_tx(mic, tx_chunk, sizeof(tx_chunk) /
                                sizeof(tx_chunk[0]), status);
            tx_pos = 0;
            mic = NULL;
            if (tx_len == 0)
                break;
        }
        n = tx_len - tx_pos;
        if (n > BB_HALF - filled)
            n = BB_HALF - filled;
#if defined(PLATFORM_C62)
        /*
         * The C62 transmit path inverts, as the M17 modulator does.
         * Without this the on-air symbols are upside down.
         */
        {
            size_t s;

            for (s = 0; s < n; s++)
                idle[filled + s] = (int16_t) -tx_chunk[tx_pos + s];
        }
#else
        memcpy(idle + filled, tx_chunk + tx_pos, n * sizeof(int16_t));
#endif
        tx_pos += n;
        filled += n;
    }
    if (filled < BB_HALF)
        memset(idle + filled, 0, (BB_HALF - filled) * sizeof(int16_t));
    outputStream_sync(tx_id, true);
}

void dv_io_begin(int new_kind)
{
    memset(bb_buf, 0, sizeof(bb_buf));
    memset(tx_ring, 0, sizeof(tx_ring));
    memset(tx_chunk, 0, sizeof(tx_chunk));
    memset(mic_buf, 0, sizeof(mic_buf));
    memset(mic_acc, 0, sizeof(mic_acc));
    memset(spk_buf, 0, sizeof(spk_buf));
    kind = new_kind;
    rate = 0;
    start_rx = 1;
    denied = 0;
    deny_ticks = 0;
}

void dv_io_end(void)
{
    start_rx = 0;
    stop_stream(&bb_path, &bb_id);
    stop_stream(&tx_path, &tx_id);
    stop_stream(&mic_path, &mic_id);
    stop_stream(&spk_path, &spk_id);
    radio_disableRtx();
    platform_ledOff(GREEN);
    platform_ledOff(RED);
    if (denied)
        platform_beepStop();
    denied = 0;
}

static int encode_kind(void)
{
    return (kind == DV_KIND_DSTAR) ? MBE_DSTAR : MBE_PLUS;
}

void dv_io_update(rtxStatus_t *status)
{
    int want;

    if (status == NULL)
        return;

    want = rate_of(status);
    if (want != rate) {
        rate = want;
        dv_link_reset(kind, rate);
    }

    if (status->opStatus == TX) {
        if (!platform_getPttStatus() || !mbe_can_encode(encode_kind())) {
            stop_stream(&tx_path, &tx_id);
            stop_stream(&mic_path, &mic_id);
            platform_ledOff(RED);
            status->opStatus = OFF;
            start_rx = 1;
            return;
        }
        platform_ledOn(RED);
        pump_tx(status);
        return;
    }

    if (platform_getPttStatus() && status->txDisable == 0 &&
        status->opStatus != OFF) {
        int allowed = mbe_can_encode(encode_kind());

#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
        if (allowed && !freq_tx_permitted(status->txFrequency, false))
            allowed = 0;
#endif
        if (!allowed) {
            if (!denied) {
                platform_beepStart(400);
                denied = 1;
                deny_ticks = 0;
            }
            if (deny_ticks < 5)
                deny_ticks++;
            if (deny_ticks == 5)
                platform_beepStop();
            sleepFor(0, 30);
            return;
        }
        if (denied) {
            platform_beepStop();
            denied = 0;
        }
        open_tx(status);
        status->opStatus = TX;
        return;
    }

    if (denied && !platform_getPttStatus()) {
        platform_beepStop();
        denied = 0;
    }

    if (status->opStatus == OFF) {
        radio_disableRtx();
        if (start_rx) {
            status->opStatus = RX;
            return;
        }
        sleepFor(0, 30);
        return;
    }

    if (start_rx || bb_id < 0)
        open_rx(rate);

    if (bb_id < 0 || audioPath_getStatus(bb_path) != PATH_OPEN) {
        sleepFor(0, 10);
        return;
    }

    {
        dataBlock_t block = inputStream_getData(bb_id);

        if (block.data == NULL) {
            sleepFor(0, 10);
            return;
        }
        dv_link_rx(block.data, block.len, status);
    }
    /*
     * The baseband keeps a block ready, so this thread would otherwise
     * run again at once and the UI never gets the CPU.
     */
    sleepFor(0, 5);
    play_pcm();

    if (dv_link_synced())
        platform_ledOn(GREEN);
    else
        platform_ledOff(GREEN);
}

bool dv_io_synced(void)
{
    return dv_link_synced() != 0;
}
