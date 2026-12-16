/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DPMR_H
#define DPMR_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DPMR_SYNC_BITS  48
#define DPMR_FRAME_BITS 192
#define DPMR_VOICE_BITS 72

/**
 * Direct-mode header plus one voice codeword.
 * called and own use 24 bits.
 */
typedef struct
{
    uint32_t called;
    uint32_t own;
    uint8_t  voice[9];
}
dpmr_frame_t;

size_t dpmr_sync_dibits(uint8_t *dibits);

int dpmr_frame_encode(const dpmr_frame_t *frame, uint8_t out[24]);
int dpmr_frame_decode(const uint8_t in[24], dpmr_frame_t *frame);

void dpmr_bits_to_dibits(const uint8_t in[24], uint8_t dibits[96]);
void dpmr_dibits_to_bits(const uint8_t dibits[96], uint8_t out[24]);

/*
 * Transmit side of ETSI TS 102 658 (dPMR Mode 1, voice), 2400 symbols/s.
 * Every function writes dibits (bit 1 then bit 0 of each symbol: 01 = +3,
 * 00 = +1, 10 = -1, 11 = -3), ready for a 4FSK modulator.
 *
 * A voice call is one header frame, superframes of four 80 ms payload
 * frames (FN 0..3, four 20 ms AMBE+2 voice frames each, in the DMR bit
 * layout), then an end frame.
 */
#define DPMR_SYMS_FRAME   192   /* one 80 ms frame */
#define DPMR_SYMS_END     48    /* FS3 + END0 + END1 */
#define DPMR_PREAMBLE_MIN 72    /* bits */

/**
 * \brief Air interface ID of a dialled 7-digit number (clause A.1.2.1.1.6,
 * function B2): "0001234" gives 1 x 121 + 2 x 11 + ... in base 11 for
 * the last four digits. Numbers above 9999999 are sent as they are.
 */
uint32_t dpmr_ai_id(uint32_t number);

/**
 * \brief Inverse of dpmr_ai_id(), for display ('*' digits become 0).
 */
uint32_t dpmr_ai_number(uint32_t ai);

/**
 * \brief Channel code (0..63) of a channel centre frequency, clause
 * 6.1.5.1 (used when none is programmed): 64 x (f modulo 0,4 MHz), less
 * one half in a 6,25 kHz raster.
 */
uint8_t dpmr_channel_code(uint32_t freq_hz);

/**
 * \brief Header frame (Communications_Start, MT 0): preamble, FS1, HI0,
 * channel code, HI1.
 *
 * @param preamble_bits: preamble length, at least 72, a multiple of 8.
 * @return the number of dibits written: preamble_bits / 2 + 156.
 */
size_t dpmr_tx_header(uint32_t called, uint32_t own, uint8_t cc,
                      unsigned preamble_bits, uint8_t *dibits);

/**
 * \brief One payload frame: FS2 (FN 0 and 2) or the channel code (FN 1
 * and 3), the CCH, then four TCH.
 *
 * @param fn: frame number in the superframe, 0..3. FN 0/1 carry the
 * called ID, 2/3 the own ID.
 * @param tch: four voice frames, 72 bits each, packed MSB first.
 */
void dpmr_tx_payload(unsigned fn, uint32_t called, uint32_t own, uint8_t cc,
                     const uint8_t tch[4][9],
                     uint8_t dibits[DPMR_SYMS_FRAME]);

/**
 * \brief End frame: FS3 then END0 and END1 (normal end, no status).
 */
void dpmr_tx_end(uint8_t dibits[DPMR_SYMS_END]);

/**
 * \brief Transmit pulse, root-raised cosine 0.2 (clause 14.2.2.2), for
 * nxdn_mod_set_pulse(): 10 rows of 9 taps, Q14.
 */
const int16_t *dpmr_tx_pulse_rows(void);

#ifdef __cplusplus
}
#endif

#endif /* DPMR_H */
