/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef POCSAG_H
#define POCSAG_H

/*
 * POCSAG receiver (ITU-R M.584): 2-FSK NRZ at 512, 1200 or 2400 baud,
 * from the flat FM discriminator. One pocsag_rx_t per baud rate; feed
 * them the same samples and the right one locks.
 *
 * A transmission is a preamble of 576 alternating bits, then batches of
 * a sync codeword and 16 codewords (8 frames of 2). A codeword is 32
 * bits: 21 data bits, BCH(31,21) and even parity; up to 2 bit errors are
 * corrected. An address codeword gives the RIC (18 bits and the frame
 * number) and a function (0-3); the message codewords that follow carry
 * 20 bits each: 4-bit BCD digits (numeric) or 7-bit ASCII (alpha), both
 * least significant bit first.
 */

#include <stdbool.h>
#include <stdint.h>

#define POCSAG_SYNC 0x7CD215D8u
#define POCSAG_IDLE 0x7A89C197u
#define POCSAG_TEXT_MAX 240 /* characters kept of a message */
#define POCSAG_BITS_MAX (POCSAG_TEXT_MAX * 7)
#define POCSAG_CW_MAX ((POCSAG_BITS_MAX + 19) / 20) /* message codewords */

/** A decoded message. */
typedef struct {
    uint32_t ric;   /* address (capcode)                       */
    uint8_t func;   /* function bits, 0-3                      */
    uint16_t baud;  /* 512, 1200, 2400                         */
    uint8_t fixed;  /* bit errors corrected                    */
    bool alpha;     /* text decoded as alphanumeric            */
    uint16_t nbits; /* message bits received                   */
    uint8_t bits[POCSAG_BITS_MAX / 8 + 3]; /* first bit is the MSB */
    uint8_t bad[(POCSAG_CW_MAX + 7) / 8];  /* codewords not corrected */
    char text[POCSAG_TEXT_MAX + 1];        /* "" for a tone-only page    */
} pocsag_msg_t;

typedef void (*pocsag_cb_t)(const pocsag_msg_t *msg, void *ctx);

/* How function bits choose numeric or alphanumeric text. */
enum {
    POCSAG_TEXT_AUTO = 0, /* 0 numeric, 1-3 alphanumeric (usual) */
    POCSAG_TEXT_NUMERIC,
    POCSAG_TEXT_ALPHA,
};

typedef struct {
    uint16_t baud;
    uint32_t fs;     /* input sample rate                      */
    uint32_t inc;    /* clock phase step, 2^32 a bit           */
    uint32_t phase;
    int32_t mid;     /* slicer level, x 256                    */
    int32_t acc;     /* sum over the bit                       */
    int32_t prev;    /* previous sample minus mid              */
    int16_t box[32]; /* half-bit moving average (noise)        */
    int32_t box_sum;
    uint8_t box_len;
    uint8_t box_pos;
    uint32_t hist; /* bits before the sync candidate         */
    uint32_t sr;   /* last 32 bits                           */
    bool synced;
    bool inverted;
    uint8_t nbits;  /* bits of the codeword being read        */
    uint8_t ncw;    /* codewords read in the batch, 0-16      */
    uint8_t misses; /* batches without a clean sync           */
    /* Message being received */
    bool in_msg;
    uint32_t ric;
    uint8_t func;
    uint8_t fixed;
    uint16_t nmbits;
    uint8_t mbits[POCSAG_BITS_MAX / 8 + 3];
    uint8_t mbad[(POCSAG_CW_MAX + 7) / 8];
    uint8_t bad_run; /* uncorrectable codewords in a row */
    uint32_t syncs;  /* batches synced, for the screen          */
    uint32_t errors; /* codewords that could not be corrected   */
    pocsag_cb_t cb;
    void *ctx;
    uint8_t text_mode;
} pocsag_rx_t;

/** \brief Ready a receiver for one baud rate and an input rate. */
void pocsag_init(pocsag_rx_t *rx, uint16_t baud, uint32_t fs, pocsag_cb_t cb,
                 void *ctx);

/** \brief One discriminator sample (any scale, centred or not). */
void pocsag_push(pocsag_rx_t *rx, int16_t x);

/**
 * \brief Text of message bits, as digits (BCD, 4 bits) or alphanumeric
 * (7-bit ASCII), least significant bit first; out holds
 * POCSAG_TEXT_MAX + 1 characters.
 */
void pocsag_text(const uint8_t *bits, const uint8_t *bad, unsigned nbits,
                 bool alpha, char *out);

/** \brief Codeword check: corrects up to 2 bits in *cw.
 *
 * @return the bits corrected (0-2), or -1 if not a valid codeword.
 */
int pocsag_correct(uint32_t *cw);

/** \brief A codeword from 21 data bits (BCH and parity added). */
uint32_t pocsag_encode(uint32_t data21);

#endif /* POCSAG_H */
