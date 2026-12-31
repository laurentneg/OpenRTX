/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "rtx/dv_io.h"
#include "core/mic_agc.h"
#include "core/mic_gain.h"
#include "core/mic_noise.h"
#include "core/audio_path.h"
#include "core/audio_stream.h"
#include "core/freq_limits.h"
#include "interfaces/delays.h"
#include "interfaces/platform.h"
#include "interfaces/radio.h"
#include "protocols/dv/fsk4.h"
#include "protocols/mbe_codec.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ZEPHYR__
#include <zephyr/kernel.h>
#endif

#define BB_HALF 480
/* D-STAR transmits at 48 kHz: a 20 ms half is 960 samples (96 bits). */
#define TX_HALF_MAX 960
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
static size_t stream_half = BB_HALF;
/* Transmit stream: samples handed to the codec, and their rate */
static uint32_t tx_synced;
static uint32_t tx_sr = 8000;
static int tx_gated;

/* Platforms without a burst-keyed amplifier keep it on */
__attribute__((weak)) void radio_txGate(uint32_t phase_us, uint32_t on_us,
                                        uint32_t period_us)
{
    (void) phase_us;
    (void) on_us;
    (void) period_us;
}

/*
 * The half that starts sample half_start of the stream now leaves for
 * the codec: key the amplifier on the DMR bursts (Settings "TS gate"),
 * so that a repeater's other slot stays free for another radio.
 */
static void tx_gate_step(uint32_t half_start)
{
    uint32_t first, period, len;
    int64_t d;
    uint32_t ph;

    if (!dv_link_dmr_gate(&first, &period, &len) || period == 0) {
        if (tx_gated)
            radio_txGate(0, 0, 0);
        tx_gated = 0;
        return;
    }
    d = ((int64_t) first - (int64_t) half_start) % (int64_t) period;
    if (d < 0)
        d += period;
    ph = (uint32_t) d;
    radio_txGate((uint32_t) ((uint64_t) ph * 1000000u / tx_sr),
                 (uint32_t) ((uint64_t) len * 1000000u / tx_sr),
                 (uint32_t) ((uint64_t) period * 1000000u / tx_sr));
    tx_gated = 1;
}

/* One callback about every 20 ms, so decoded voice can be played. */
static size_t half_for_rate(void)
{
    int sps = dv_link_sample_rate(kind);
    size_t half = (size_t) sps / 50u;

    if (half < 80)
        half = 80;
    if (half > BB_HALF)
        half = BB_HALF;
    return half;
}

static int start_rx;
static int denied;
static int deny_ticks;
static int tx_closing;
/*
 * End-of-transmission guard. The engine must finish within a few
 * hundred ms of PTT release (end frame, two tail halves). If it has
 * not after DV_TX_END_ABORT_MS, the end is asked again (a reset of the
 * engine may have cleared it); DV_TX_END_FORCE_MS later the
 * transmitter goes off without it, so that PTT works again.
 */
#define DV_TX_END_ABORT_MS 2500
#define DV_TX_END_FORCE_MS 1000
static long long tx_close_tick;
static int tx_aborted;
/* Halves played after the last frame, before the stream stops */
static int tx_tail;
static int spk_gap;

/*
 * Vocoder work runs on the RTX thread (already a 40 KB PSRAM stack).
 * A second thread needed another 40 KB and overflowed PSRAMAP. One
 * AMBE step fits in the idle half window before the next fill.
 */
static rtxStatus_t *work_status;

static void vocode_step(void)
{
    if (work_status != NULL)
        dv_link_work(work_status);
}

/*
 * Voice encoder thread, NXDN and C4FM transmit only.
 *
 * One AMBE encode takes 20 to 100 ms on this radio (measured: max
 * 99 ms, 32 of 50 halves late). Run on the RTX thread between two
 * 20 ms DMA halves, it made the codec replay old halves and the far
 * radio dropped the call right after the header. On its own thread,
 * below the RTX thread, the fill is never late: when the voice is not
 * ready the frame goes out with coded silence and the call holds.
 *
 * The stack comes from the PSRAM pool (malloc is wrapped), as for the
 * TETRA speech thread. If it cannot start, encoding stays inline.
 */
#define ENC_STACK (32 * 1024)

#if defined(PLATFORM_C62) && !defined(C62_BASEBAND_DUMP)
#define DV_TX_TIMING
#include <stdio.h>
#endif

#if defined(DV_TX_TIMING)
/* Slowest encode on the encoder thread since the last report. */
static volatile long long tm_thr_max;
#endif

#if defined(DV_TX_TIMING)
static long long rx_rep_tick;
static unsigned rx_rep_gaps;
static long long rx_dec_max;
static unsigned rx_in_late;
static long long rx_in_tick;

static void rx_report(void)
{
    unsigned rx_sf, rx_drop, tx_sf, tx_sil;
    long long now = getTick();

    if (now - rx_rep_tick < 1000)
        return;
    rx_rep_tick = now;
    dv_link_stats(&rx_sf, &rx_drop, &tx_sf, &tx_sil);
    if (rx_sf != 0 || rx_drop != 0 || rx_rep_gaps != 0)
        printf("dv rx: superframes %u, slots dropped %u, speaker gaps %u, "
               "decode max %lld ms, input late %u\n",
               rx_sf, rx_drop, rx_rep_gaps, rx_dec_max, rx_in_late);
    rx_rep_gaps = 0;
    rx_in_late = 0;
    rx_dec_max = 0;
}
#endif

static pthread_t enc_thread;
static pthread_attr_t enc_attr;
static volatile int enc_quit;
static int enc_running;
static void *enc_stack;
static rtxStatus_t *enc_status;
#ifdef __ZEPHYR__
static k_tid_t rtx_tid;
static int rtx_prio;
static int rtx_boosted;
static int enc_prio;
#endif

static void *enc_main(void *arg)
{
    (void) arg;
#ifdef __ZEPHYR__
    k_thread_priority_set(k_current_get(), enc_prio);
#endif
    while (!enc_quit) {
        int did;
#if defined(DV_TX_TIMING)
        long long t = getTick();
#endif

        did = dv_link_prime(enc_status);
#if defined(DV_TX_TIMING)
        t = getTick() - t;
        if (did && t > tm_thr_max)
            tm_thr_max = t;
#endif
        if (did) {
#ifdef __ZEPHYR__
            /* Let the UI, at the same priority, have a turn. */
            k_yield();
#endif
        } else {
            sleepFor(0, 5);
        }
    }
    return NULL;
}

static void enc_restore_prio(void)
{
#ifdef __ZEPHYR__
    if (rtx_boosted)
        k_thread_priority_set(rtx_tid, rtx_prio);
    rtx_boosted = 0;
#endif
}

static void enc_start(rtxStatus_t *status, int mode_kind)
{
    if (enc_running)
        return;
    if (mode_kind != DV_KIND_NXDN && mode_kind != DV_KIND_YSF &&
        mode_kind != DV_KIND_DSTAR && mode_kind != DV_KIND_DMR &&
        mode_kind != DV_KIND_P25 && mode_kind != DV_KIND_DPMR)
        return;
    enc_status = status;
    enc_quit = 0;
#ifdef __ZEPHYR__
    /* The encoder must sit below the RTX thread. */
    rtx_tid = k_current_get();
    rtx_prio = k_thread_priority_get(rtx_tid);
    rtx_boosted = 0;
    if (rtx_prio < K_LOWEST_APPLICATION_THREAD_PRIO) {
        enc_prio = rtx_prio + 1;
    } else {
        enc_prio = rtx_prio;
        k_thread_priority_set(rtx_tid, rtx_prio - 1);
        rtx_boosted = 1;
    }
#endif
    pthread_attr_init(&enc_attr);
#ifdef __ZEPHYR__
    enc_stack = malloc(ENC_STACK);
    if (enc_stack == NULL) {
        enc_restore_prio();
        return;
    }
    pthread_attr_setstack(&enc_attr, enc_stack, ENC_STACK);
#else
    pthread_attr_setstacksize(&enc_attr, ENC_STACK);
#endif
    enc_running = pthread_create(&enc_thread, &enc_attr, enc_main,
                                 NULL) == 0;
    if (!enc_running) {
        free(enc_stack);
        enc_stack = NULL;
        enc_restore_prio();
    }
}

static void enc_stop(void)
{
    if (!enc_running)
        return;
    enc_quit = 1;
    pthread_join(enc_thread, NULL);
    enc_running = 0;
    free(enc_stack);
    enc_stack = NULL;
    enc_restore_prio();
}

static pathId bb_path = -1;
static streamId bb_id = -1;
static DV_RAM int16_t bb_buf[2 * BB_HALF];
#if defined(CONFIG_DVAUTO) && defined(CONFIG_P25_RX) && defined(CONFIG_YSF)
/*
 * Auto reads the discriminator at 48 kHz, for P25 (dv_link_auto_p25()).
 * The other modes get one sample in six of it, what the C62 codec driver
 * hands over at 8 kHz.
 */
#define AUTO_WIDE
#define WIDE_RATE 48000
#define WIDE_STEP 6
static DV_RAM int16_t wide_buf[2 * BB_HALF * WIDE_STEP];
#endif

static pathId tx_path = -1;
static streamId tx_id = -1;
static DV_RAM int16_t tx_ring[2 * TX_HALF_MAX];
/* One NXDN/YSF frame is under 1 KB of samples; keep a little headroom. */
static DV_RAM int16_t tx_chunk[2048];
static size_t tx_len;
static size_t tx_pos;

static pathId mic_path = -1;
static streamId mic_id = -1;
static DV_RAM int16_t mic_buf[2 * MIC_FRAME];
static DV_RAM int16_t mic_acc[MIC_FRAME];
/* Kept from one over to the next */
static micAgc_t mic_agc = { MIC_AGC_START_Q8 };
static DV_RAM micNoise_t mic_noise;

static pathId spk_path = -1;
static streamId spk_id = -1;
static DV_RAM int16_t spk_buf[2 * MIC_FRAME];

static int rate_of(const rtxStatus_t *status)
{
    /*
     * NXDN: 6.25 kHz (2400 sym/s), or 12.5 kHz (4800 sym/s) when the
     * channel sets bit 6 of its NXDN byte.
     */
    if (kind == DV_KIND_NXDN)
        return (status->dv.nxdn_96 & 0x40u) ? 4800 : 2400;
    if (kind == DV_KIND_DPMR)
        return 2400;
    if (kind == DV_KIND_YSF)
        return 4800;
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
    int have;

    if (spk_id >= 0) {
        idle = outputStream_getIdleBuffer(spk_id);
        if (idle == NULL)
            return;
        have = dv_link_take_pcm(pcm) == 0;
        /*
         * A late or missing frame used to leave the last half in
         * the DMA. The codec repeats it, so speech runs slow and
         * the end of the call loops for seconds.
         */
        if (!have) {
#if defined(DV_TX_TIMING)
            rx_rep_gaps++;
#endif
            /*
             * Always sync. Skipping sync left the DMA on the last
             * half and the voice ran slow and choppy. After a short
             * silence hang, stop so the tail cannot loop.
             */
            spk_gap++;
            if (spk_gap > 10) {
                stop_stream(&spk_path, &spk_id);
                spk_gap = 0;
                return;
            }
            memset(pcm, 0, sizeof(pcm));
        } else {
            spk_gap = 0;
        }
        memcpy(idle, pcm, sizeof(pcm));
        vocode_step();
        outputStream_sync(spk_id, true);
        return;
    }

    if (dv_link_take_pcm(pcm) != 0)
        return;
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
    idle = outputStream_getIdleBuffer(spk_id);
    if (idle == NULL)
        return;
    memcpy(idle, pcm, sizeof(pcm));
    vocode_step();
    outputStream_sync(spk_id, true);
}

static void open_rx(int new_rate)
{
    stop_stream(&bb_path, &bb_id);
    dv_link_reset(kind, new_rate);
    bb_path = audioPath_request(SOURCE_RTX, SINK_MCU, PRIO_RX);
    if (bb_path < 0)
        return;
    stream_half = half_for_rate();
#ifdef AUTO_WIDE
    if (kind == DV_KIND_AUTO)
        bb_id = audioStream_start(bb_path, wide_buf,
                                  2 * stream_half * WIDE_STEP, WIDE_RATE,
                                  STREAM_INPUT | BUF_CIRC_DOUBLE);
    else
#endif
    bb_id = audioStream_start(bb_path, bb_buf, 2 * stream_half,
                              (uint32_t) dv_link_sample_rate(kind),
                              STREAM_INPUT | BUF_CIRC_DOUBLE);
    if (bb_id < 0) {
        audioPath_release(bb_path);
        bb_path = -1;
        return;
    }
    radio_enableRx();
    start_rx = 0;
}

#ifdef AUTO_WIDE
/* A 48 kHz half: P25 on all of it, the other modes on one in six. */
static void wide_rx(const int16_t *samples, size_t n, rtxStatus_t *status)
{
    size_t got = 0;
    size_t i;

    dv_link_auto_p25(samples, n);
    for (i = 0; i < n && got < BB_HALF; i += WIDE_STEP)
        bb_buf[got++] = samples[i];
    dv_link_rx(bb_buf, got, status);
}
#endif

static uint32_t tx_rate_hz(void)
{
    /*
     * D-STAR TX uses the 48 kHz GMSK path, dPMR the 8 kHz 4FSK one;
     * their receivers keep their own rates.
     */
    return (uint32_t) dv_link_tx_sample_rate(kind);
}

static void open_tx(rtxStatus_t *status)
{
    uint32_t sr;

    stop_stream(&bb_path, &bb_id);
    stop_stream(&spk_path, &spk_id);
    radio_disableRtx();
    dv_link_reset(kind, rate);
    radio_enableTx();

    tx_path = audioPath_request(SOURCE_MCU, SINK_RTX, PRIO_TX);
    if (tx_path < 0)
        return;
    memset(tx_ring, 0, sizeof(tx_ring));
    /*
     * 20 ms halves in every mode, D-STAR included (960 samples at
     * 48 kHz, one voice frame). Each half also waits for the next
     * 20 ms microphone frame: with 10 ms D-STAR halves that wait made
     * every other half late, the codec replayed the old one and the
     * GMSK stream was garbage from the header on.
     */
    sr = tx_rate_hz();
    tx_sr = sr;
    tx_synced = 0;
    tx_gated = 0;
    stream_half = (size_t) sr / 50u;
    if (stream_half > TX_HALF_MAX)
        stream_half = TX_HALF_MAX;
    if (stream_half < 80)
        stream_half = 80;
    tx_id = audioStream_start(tx_path, tx_ring, 2 * stream_half, sr,
                              STREAM_OUTPUT | BUF_CIRC_DOUBLE);
    if (tx_id < 0) {
        audioPath_release(tx_path);
        tx_path = -1;
        return;
    }
    /*
     * Do not sync(false) on an empty ring: that puts centre-frequency
     * zeros on the air before the preamble. Fill the first half here,
     * same pattern as the M17 modulator.
     */
    tx_len = 0;
    tx_pos = 0;
    {
        stream_sample_t *idle = outputStream_getIdleBuffer(tx_id);
        size_t filled = 0;

        if (idle != NULL) {
            while (filled < stream_half) {
                size_t n;

                if (tx_pos >= tx_len) {
                    tx_len = dv_link_tx(NULL, tx_chunk,
                                        sizeof(tx_chunk) /
                                        sizeof(tx_chunk[0]),
                                        status);
                    tx_pos = 0;
                    if (tx_len == 0)
                        break;
                }
                n = tx_len - tx_pos;
                if (n > stream_half - filled)
                    n = stream_half - filled;
#if defined(PLATFORM_C62)
                {
                    size_t s;

                    for (s = 0; s < n; s++)
                        idle[filled + s] =
                            (int16_t) -tx_chunk[tx_pos + s];
                }
#else
                memcpy(idle + filled, tx_chunk + tx_pos,
                       n * sizeof(int16_t));
#endif
                tx_pos += n;
                filled += n;
            }
            if (filled > 0 && filled < stream_half) {
                int16_t hold = idle[filled - 1];
                size_t s;

                for (s = filled; s < stream_half; s++)
                    idle[s] = hold;
            }
            if (filled > 0) {
                outputStream_sync(tx_id, true);
                tx_gate_step(tx_synced);
                tx_synced += (uint32_t) stream_half;
            }
        }
    }

    mic_noise_begin(&mic_noise);
    mic_path = audioPath_request(SOURCE_MIC, SINK_MCU, PRIO_TX);
    if (mic_path >= 0) {
        mic_id = audioStream_start(mic_path, mic_buf, 2 * MIC_FRAME, 8000,
                                   STREAM_INPUT | BUF_CIRC_DOUBLE);
        if (mic_id < 0) {
            audioPath_release(mic_path);
            mic_path = -1;
        }
    }
    if (tx_id >= 0)
        enc_start(status, kind);
}

#if defined(DV_TX_TIMING)
/* TX timing report on the console, one line every 50 halves. */
static long long tm_enc_max;
static long long tm_mic_max;
/* Microphone level over the last second, raw from the codec. */
static int tm_mic_peak;
static unsigned tm_mic_clip;
static unsigned long long tm_mic_sq;
static unsigned tm_mic_n;

static void mic_level(const int16_t *mic)
{
    unsigned i;

    for (i = 0; i < MIC_FRAME; i++) {
        int a = mic[i] < 0 ? -(int) mic[i] : mic[i];

        if (a > tm_mic_peak)
            tm_mic_peak = a;
        if (a >= 32000)
            tm_mic_clip++;
        tm_mic_sq += (unsigned long long) ((long long) a * a);
    }
    tm_mic_n += MIC_FRAME;
}
static unsigned tm_late;
static unsigned tm_halves;

static void tx_timing(long long enc, long long mic, int late)
{
    if (enc > tm_enc_max)
        tm_enc_max = enc;
    if (mic > tm_mic_max)
        tm_mic_max = mic;
    if (late)
        tm_late++;
    if (++tm_halves < 50)
        return;
    {
        unsigned rx_sf, rx_drop, tx_sf, tx_sil;

        dv_link_stats(&rx_sf, &rx_drop, &tx_sf, &tx_sil);
        printf("dv tx: encode max %lld ms (thread %lld ms), mic wait max "
               "%lld ms, late %u/50, superframes %u, silence %u\n",
               tm_enc_max, (long long) tm_thr_max, tm_mic_max, tm_late,
               tx_sf, tx_sil);
        tm_thr_max = 0;
        if (tm_mic_n > 0) {
            unsigned rms = 0;
            unsigned long long ms = tm_mic_sq / tm_mic_n;

            while ((unsigned long long) (rms + 1) * (rms + 1) <= ms)
                rms++;
            printf("dv tx: mic peak %d rms %u (full scale 32767),"
                   " clipped %u, gain x%d.%02d\n", tm_mic_peak, rms,
                   tm_mic_clip, (int) (mic_agc.gain_q8 >> 8),
                   (int) (((mic_agc.gain_q8 & 255) * 100) >> 8));
        }
        tm_mic_peak = 0;
        tm_mic_clip = 0;
        tm_mic_sq = 0;
        tm_mic_n = 0;
    }
    tm_enc_max = 0;
    tm_mic_max = 0;
    tm_late = 0;
    tm_halves = 0;
}
#endif

/*
 * One 20 ms TX half per call: fill, then microphone and vocoder,
 * then wait for the boundary.
 *
 * The old order was microphone, fill, wait, encode. After the wait
 * only 20 ms were left for the encode plus the wait for the next
 * microphone half, whose phase is unrelated to the TX one. When that
 * ran over, the codec replayed the previous half and the far radio
 * lost sync right after the header. Filling first leaves almost the
 * whole 40 ms until the next fill for the microphone and the encode.
 */
static void pump_tx(rtxStatus_t *status)
{
    stream_sample_t *idle;
    size_t filled = 0;
#if defined(DV_TX_TIMING)
    long long t0;
    long long t1;
    long long t2;
    long long t3;
#endif

    if (tx_id < 0)
        return;

    idle = outputStream_getIdleBuffer(tx_id);
    if (idle == NULL) {
        sleepFor(0, 5);
        return;
    }

    while (filled < stream_half) {
        size_t n;

        if (tx_pos >= tx_len) {
            tx_len = dv_link_tx(mic_id >= 0 ? mic_acc : NULL, tx_chunk,
                                sizeof(tx_chunk) / sizeof(tx_chunk[0]),
                                status);
            tx_pos = 0;
            if (tx_len == 0)
                break;
        }
        n = tx_len - tx_pos;
        if (n > stream_half - filled)
            n = stream_half - filled;
#if defined(PLATFORM_C62)
        /*
         * The C62 transmit path inverts, as the M17 modulator
         * does. Without this the on-air symbols are upside down.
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
    /*
     * Never write zeros into a 4FSK stream: that is a hole at centre
     * frequency and the far radio drops. Hold the last sample.
     */
    if (filled > 0 && filled < stream_half) {
        int16_t hold = idle[filled - 1];
        size_t s;

        for (s = filled; s < stream_half; s++)
            idle[s] = hold;
        filled = stream_half;
    }
    if (filled == 0) {
        sleepFor(0, 5);
        return;
    }
    dv_link_after_tx(tx_pos >= tx_len);

#if defined(DV_TX_TIMING)
    t0 = getTick();
#endif
    if (mic_id >= 0) {
        dataBlock_t block = inputStream_getData(mic_id);

        if (block.data != NULL && block.len >= MIC_FRAME) {
            memcpy(mic_acc, block.data, sizeof(mic_acc));
#if defined(DV_TX_TIMING)
            mic_level(mic_acc);
#endif
            /*
             * Every digital mode encodes the microphone at the same
             * level, speech peaks near -3 dBFS (core/mic_agc.c): it
             * went in raw and sounded weak at the far end (D-STAR had
             * its own +6 dB, the others nothing). Mic Gain Dig of the
             * settings comes after it, soft limited (core/mic_gain.h):
             * before the AGC it would be undone. The sound between
             * words is turned down, and does not raise the AGC
             * (core/mic_noise.h).
             */
            if (mic_noise_on()) {
                float from_db, to_db;
                bool speech = mic_noise_process(&mic_noise, mic_acc,
                                                &from_db, &to_db);

                mic_agc_process_speech(&mic_agc, mic_acc, MIC_FRAME,
                                       speech);
                mic_noise_apply(mic_acc, from_db, to_db);
            } else {
                mic_agc_process(&mic_agc, mic_acc, MIC_FRAME);
            }
            mic_gain_apply_soft(mic_acc, MIC_FRAME, mic_gain_dig_db());
            dv_link_push_mic(mic_acc);
        }
    }
#if defined(DV_TX_TIMING)
    t1 = getTick();
#endif
    /* One AMBE slot while the previous half still plays. */
    if (kind != DV_KIND_DSTAR && !enc_running)
        vocode_step();
#if defined(DV_TX_TIMING)
    t2 = getTick();
#endif
    outputStream_sync(tx_id, true);
    tx_gate_step(tx_synced);
    tx_synced += (uint32_t) stream_half;
#if defined(DV_TX_TIMING)
    t3 = getTick();
    /* No wait at all on the boundary: this half was already late. */
    tx_timing(t2 - t1, t1 - t0, (t3 - t2) == 0);
#endif
}

void dv_io_begin(int new_kind)
{
    memset(bb_buf, 0, sizeof(bb_buf));
#ifdef AUTO_WIDE
    memset(wide_buf, 0, sizeof(wide_buf));
#endif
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
    tx_closing = 0;
    tx_tail = 0;
    tx_aborted = 0;
    spk_gap = 0;
    work_status = NULL;
    if (kind == DV_KIND_DSTAR)
        (void) mbe_can_encode(MBE_DSTAR);
}

void dv_io_end(void)
{
    enc_stop();
    work_status = NULL;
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
    tx_closing = 0;
}

static int encode_kind(void)
{
    return (kind == DV_KIND_DSTAR) ? MBE_DSTAR : MBE_PLUS;
}

/*
 * D-STAR voice uses a second encoder (3600x2400). Creating it while
 * the PA was already on never returned and the radio stayed keyed,
 * so dv_io_begin creates it on entering the mode, receiving. If that
 * failed, D-STAR still transmits, with coded silence.
 */
static int tx_vocoder_ready(void)
{
    if (kind == DV_KIND_DSTAR)
        return 1;
    /* P25: the C4FM VW (IMBE) encoder, made when the mode is set */
    if (kind == DV_KIND_P25)
        return mbe_prepare_imbe_vw() == 0;
    return mbe_can_encode(encode_kind());
}

/* Transmission over: the streams stop and the radio goes back to RX. */
/* Set by dv_io_close(): end the call with the PTT still held */
static int tx_close_req;

void dv_io_close(void)
{
    tx_close_req = 1;
}

static void tx_off(rtxStatus_t *status)
{
    tx_close_req = 0;
    tx_closing = 0;
    tx_tail = 0;
    tx_aborted = 0;
    stop_stream(&tx_path, &tx_id);
    stop_stream(&mic_path, &mic_id);
    enc_stop();
    platform_ledOff(RED);
    status->opStatus = OFF;
    start_rx = 1;
}

void dv_io_update(rtxStatus_t *status)
{
    int want;

    if (status == NULL)
        return;

    work_status = status;

    /*
     * Never reset the engine under a transmission. In dual watch the
     * configuration switches back to the receive side on PTT release:
     * a 12.5 kHz NXDN call whose other side is 6.25 kHz (or the other
     * way round) reset the engine while it was closing. That cleared
     * the end request, the engine started a new call that no one ever
     * ended, and the radio stayed keyed (red LED, PTT ignored) until
     * it was switched off. The new rate is taken once back in RX.
     */
    want = rate_of(status);
    if (want != rate && status->opStatus != TX) {
        rate = want;
        dv_link_reset(kind, rate);
    }

    if (status->opStatus == TX) {
        if (!tx_vocoder_ready()) {
            tx_closing = 0;
            stop_stream(&tx_path, &tx_id);
            stop_stream(&mic_path, &mic_id);
            enc_stop();
            platform_ledOff(RED);
            status->opStatus = OFF;
            start_rx = 1;
            return;
        }
        if (tx_closing || tx_close_req || !platform_getPttStatus()) {
            if (!tx_closing) {
                dv_link_end();
                tx_closing = 1;
                tx_tail = 0;
                tx_close_tick = getTick();
                tx_aborted = 0;
            } else {
                long long late = getTick() - tx_close_tick;

                if (late >= DV_TX_END_ABORT_MS + DV_TX_END_FORCE_MS) {
#if defined(DV_TX_TIMING)
                    printf("dv tx: no end after %lld ms, transmitter "
                           "off\n", late);
#endif
                    tx_off(status);
                    return;
                }
                if (!tx_aborted && late >= DV_TX_END_ABORT_MS) {
#if defined(DV_TX_TIMING)
                    printf("dv tx: no end after %lld ms, end asked "
                           "again\n", late);
#endif
                    tx_aborted = 1;
                    dv_link_end();
                }
            }
            /*
             * Every mode now ends with its own closing frame (D-STAR:
             * the end pattern) and drops the carrier once it is out.
             */
            /*
             * The last frame filled a half that has only just started
             * to play, and the modulator still holds its last symbols:
             * stopping the stream there cut the end-of-call frame (NXDN
             * TX_REL, the P25 TDU...), and the far receiver, which saw
             * no end, played noise until it gave up. Its last symbols
             * out, two more halves (40 ms) so that all of it is heard.
             * D-STAR too: its end sync was cut the same way and the far
             * end played half a second of noise after PTT release.
             */
            if (tx_id >= 0 && tx_tail < 2 &&
                dv_link_finished() && tx_pos >= tx_len) {
                /* After the flush the signal is back at zero */
                tx_len = 0;
                if (tx_tail == 0)
                    tx_len = dv_link_tx_flush(tx_chunk,
                                              sizeof(tx_chunk) /
                                                  sizeof(tx_chunk[0]));
                memset(tx_chunk + tx_len, 0,
                       stream_half * sizeof(tx_chunk[0]));
                tx_len += stream_half;
                tx_pos = 0;
                tx_tail++;
                platform_ledOn(RED);
                pump_tx(status);
                return;
            }
            if (tx_id < 0 ||
                (dv_link_finished() && tx_pos >= tx_len)) {
                tx_off(status);
                return;
            }
            platform_ledOn(RED);
            pump_tx(status);
            return;
        }
        tx_closing = 0;
        platform_ledOn(RED);
        pump_tx(status);
        return;
    }

    if (platform_getPttStatus() && status->pttDisable == 0 &&
        status->opStatus != OFF) {
        /* Auto mode only listens. */
        int allowed = kind != DV_KIND_AUTO && tx_vocoder_ready();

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
        tx_close_req = 0;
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

    /*
     * The speaker and the discriminator are both 20 ms clocks. Waiting
     * on the discriminator first, then on the speaker, plays one frame
     * every 40 ms and the codec repeats the half in between.
     */
    if (spk_id >= 0)
        play_pcm();

    {
        dataBlock_t block;
#if defined(DV_TX_TIMING)
        long long t = getTick();
#endif

        vocode_step();
#if defined(DV_TX_TIMING)
        t = getTick() - t;
        if (t > rx_dec_max)
            rx_dec_max = t;
        rx_report();
#endif
        block = inputStream_getData(bb_id);
#if defined(DV_TX_TIMING)
        /*
         * Halves are 20 ms: a longer wait means this loop came after
         * a half had ended, and the driver skipped to the next one.
         */
        {
            long long now = getTick();

            if (rx_in_tick != 0 && now - rx_in_tick > 30)
                rx_in_late++;
            rx_in_tick = now;
        }
#endif
        if (block.data == NULL)
            sleepFor(0, 10);
#ifdef AUTO_WIDE
        else if (kind == DV_KIND_AUTO)
            wide_rx(block.data, block.len, status);
#endif
        else
            dv_link_rx(block.data, block.len, status);
    }
    if (spk_id < 0)
        play_pcm();

    if (dv_link_synced())
        platform_ledOn(GREEN);
    else
        platform_ledOff(GREEN);
    /* Let the UI run. The speaker sync already paces the audio. */
    sleepFor(0, 1);
}

bool dv_io_ending(void)
{
    return work_status != NULL && work_status->opStatus == TX &&
           (tx_closing || !platform_getPttStatus());
}

bool dv_io_synced(void)
{
    return dv_link_synced() != 0;
}

bool dv_io_wanted(void)
{
    return dv_link_wanted() != 0;
}
