/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Johan Denoyer (F4WAT)
 * SPDX-FileCopyrightText: Copyright 2026 Armel FAUVEAU (F4HWN)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef AFSK1200_H
#define AFSK1200_H

/*
 * Bell 202 AFSK at 1200 baud with AX.25 HDLC framing, as the KISS TNC app
 * of the UV-K1/K5 v3 custom firmware does it (kisstnc, by Johan Denoyer
 * F4WAT, on the APRS RX / TX demodulator and modulator by Armel F4HWN;
 * Apache-2.0). The demodulator is theirs, unchanged: 9.6 kHz input,
 * band-pass, 1200 and 2200 Hz correlators, AGC, three slicers with their
 * DPLL, NRZI, HDLC, FCS. The modulator writes the tones as samples at
 * 48 kHz instead of switching the BK4829 tone generator.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AFSK_RX_RATE 9600u  /**< Demodulator input, samples/s          */
#define AFSK_TX_RATE 48000u /**< Modulator output, samples/s           */
#define AX25_FRAME_MAX 330u /**< 10 addresses, ctl, PID, 256 info, FCS */
#define AX25_FRAME_MIN 17u  /**< 2 addresses, ctl, FCS (U/S frames)    */
#define AFSK_SLICERS 3u

/**
 * Called for each AX.25 frame with a good FCS, the FCS stripped. The same
 * frame from a second slicer within a second is given once.
 */
typedef void (*afsk_frame_cb)(const uint8_t *frame, uint16_t len, void *ctx);

typedef struct {
    int32_t dprev, phase;
    uint16_t n, crc;
    uint8_t wa, wb, last;
    uint8_t sr, ones, byte, nb;
    uint8_t inframe, hdr;
    uint8_t bits;
    bool pre;
    uint8_t buf[AX25_FRAME_MAX];
} afsk_slicer_t;

typedef struct {
    int32_t dc;
    int32_t x1, x2, y1, y2;
    int32_t im, qm, is, qs;
    int32_t pm, ps;
    uint32_t r, ks;
    int16_t ring[8][4];
    afsk_slicer_t sl[AFSK_SLICERS];
    uint16_t dup_len;
    uint8_t dup_f0, dup_f1;
    uint32_t dup_ms, now_ms;
    afsk_frame_cb cb;
    void *ctx;
} afsk_demod_t;

/**
 * \brief Start the demodulator.
 *
 * @param cb: called with each good frame, from afsk_demod_push.
 */
void afsk_demod_init(afsk_demod_t *d, afsk_frame_cb cb, void *ctx);

/**
 * \brief One sample at AFSK_RX_RATE, 12-bit scale (the UV-K5 ADC: a full
 * swing is about 4096 counts; the DC is removed).
 *
 * @param now_ms: a millisecond clock, for the duplicate check.
 */
void afsk_demod_push(afsk_demod_t *d, int32_t sample, uint32_t now_ms);

/**
 * \brief A slicer is inside a preamble or a frame: the channel is busy.
 */
bool afsk_demod_busy(const afsk_demod_t *d);

/** CRC-16/X.25 of a frame: the AX.25 FCS, sent low byte first. */
uint16_t ax25_fcs(const uint8_t *frame, uint16_t len);

/* Bits of the longest burst: 255 flags, the frame stuffed, the tail. */
#define AFSK_TX_BITS ((255u + 3u) * 8u + ((AX25_FRAME_MAX * 8u * 6u) / 5u) + 8u)

typedef struct {
    uint8_t bits[(AFSK_TX_BITS + 7u) / 8u]; /* NRZ, before NRZI */
    uint16_t nbits;
    uint16_t pos;   /* next bit                          */
    uint8_t sub;    /* sample within the bit (0..39)     */
    bool space;     /* tone now: 2200 Hz                 */
    uint32_t phase; /* tone phase, 2^32 a turn           */
    int16_t amp;
} afsk_mod_t;

/**
 * \brief Prepare a burst: flags, the frame with its FCS, bit-stuffed,
 * three tail flags.
 *
 * @param frame: the AX.25 frame without its FCS, at most
 * AX25_FRAME_MAX - 2 bytes.
 * @param flags: number of opening flags (TXDELAY), 1 to 255.
 * @param amp: tone amplitude in sample counts.
 * @return false if the frame does not fit.
 */
bool afsk_mod_start(afsk_mod_t *m, const uint8_t *frame, uint16_t len,
                    uint8_t flags, int16_t amp);

/**
 * \brief Next samples of the burst, at AFSK_TX_RATE.
 *
 * @return samples written; fewer than n at the end of the burst, 0 once
 * it is over.
 */
size_t afsk_mod_fill(afsk_mod_t *m, int16_t *out, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* AFSK1200_H */
