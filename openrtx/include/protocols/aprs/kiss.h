/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Johan Denoyer (F4WAT)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KISS_H
#define KISS_H

/*
 * KISS framing between a host (APRSdroid, a computer) and the TNC, as the
 * UV-K1/K5 KISS TNC app does it: data frames (command 0) both ways,
 * TXDELAY (1) and P (2) from the host honoured, the other commands
 * accepted and ignored.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "protocols/aprs/afsk1200.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KISS_FEND 0xC0u
#define KISS_FESC 0xDBu
#define KISS_TFEND 0xDCu
#define KISS_TFESC 0xDDu

#define KISS_TXDELAY_DEF 40u /**< Opening flags: 267 ms        */
#define KISS_P_DEF 63u       /**< One chance in four per slot  */

typedef struct {
    uint8_t buf[AX25_FRAME_MAX]; /* command byte, then the frame */
    uint16_t len;
    bool in, esc;
    bool ready;      /**< A data frame waits in buf[1..len-1]  */
    uint8_t flags;   /**< Opening flags (KISS TXDELAY x 1.5)   */
    uint8_t persist; /**< KISS P                               */
} kiss_rx_t;

void kiss_init(kiss_rx_t *k);

/**
 * \brief One byte from the host. While a data frame is ready, the
 * following bytes are dropped until kiss_done.
 *
 * @return true when a data frame became ready.
 */
bool kiss_byte(kiss_rx_t *k, uint8_t b);

/** \brief A line error: drop the frame being received. */
void kiss_abort(kiss_rx_t *k);

/**
 * \brief Whether a frame from the host may go on the air: an AX.25
 * address field of two to ten addresses, each byte but the last of an
 * address with its extension bit clear, then a control byte. The
 * characters are not checked: noise on the link rarely gives this
 * shape, and a host's lowercase or odd callsign still goes out.
 *
 * @param f: the frame, without its KISS command byte or FCS.
 * @param n: its length.
 */
bool ax25_tx_sane(const uint8_t *f, uint16_t n);

/** \brief The ready frame was sent (or refused): take the next one. */
void kiss_done(kiss_rx_t *k);

/** The ready frame, without its command byte. */
static inline const uint8_t *kiss_frame(const kiss_rx_t *k)
{
    return k->buf + 1;
}

static inline uint16_t kiss_frame_len(const kiss_rx_t *k)
{
    return (uint16_t)(k->len - 1u);
}

/**
 * \brief A frame as a KISS data frame: FEND, 0, the escaped bytes, FEND.
 *
 * @return bytes written, 0 if out is too small (2 * len + 3 always fits).
 */
size_t kiss_encode(const uint8_t *frame, uint16_t len, uint8_t *out,
                   size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* KISS_H */
