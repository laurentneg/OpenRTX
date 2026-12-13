/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef KISS_TNC_H
#define KISS_TNC_H

#include "rtx/rtx.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * KISS TNC (OPMODE_KISS, Menu > Apps > KISS TNC): the radio as the TNC
 * of APRSdroid or any KISS client on the serial link of the radio, as
 * the KISS TNC app of the UV-K1/K5 v3 custom firmware. Bell 202 AFSK
 * 1200 baud on the channel frequency (protocols/aprs/afsk1200.h), KISS
 * on the link (protocols/aprs/kiss.h): every AX.25 frame heard goes to
 * the host, every data frame from the host is sent once the channel is
 * clear (p-persistence, KISS TXDELAY and P).
 */

typedef struct {
    uint32_t rx;         /**< Frames heard and given to the host     */
    uint32_t tx;         /**< Frames sent on the air                 */
    uint32_t dropped;    /**< Host frames not sent (RX only, TX not
                             allowed here, not an AX.25 frame)      */
    uint32_t line_err;   /**< Bytes received with a line error       */
    uint32_t host_bytes; /**< Bytes received from the host           */
    char call[10];       /**< Source of the last frame heard         */
    int16_t rssi;        /**< RSSI of the last frame heard, dBm      */
    bool sending;
} kissStatus_t;

void kiss_tnc_begin(void);
void kiss_tnc_end(void);
void kiss_tnc_update(rtxStatus_t *status);

/** \brief A frame is being heard (the demodulator's DCD) or sent. */
bool kiss_tnc_busy(void);

void kiss_tnc_get(kissStatus_t *out);
void kiss_tnc_clear(void);

/**
 * \brief RX only: frames from the host are dropped, never sent. Off at
 * power on.
 */
void kiss_tnc_setRxOnly(bool on);
bool kiss_tnc_rxOnly(void);

/**
 * \brief Send a fixed frame to the host, without RF, to check the link:
 * APZK1 from the callsign (NOCALL if empty), UI, a status text.
 */
void kiss_tnc_sendTest(const char *callsign);

/**
 * \brief Next cable rate: 115200, 57600, 38400, 19200, 9600, then again.
 * It must match the host's (APRSdroid's TNC baud rate).
 */
void kiss_tnc_nextBaud(void);

/** \brief The cable rate in use. */
uint32_t kiss_tnc_baud(void);

/*
 * The serial link to the host. Weak, nothing: a target with a link
 * provides them. Called from the RTX thread, except write, which may
 * also come from the UI thread (kiss_tnc_sendTest).
 */

/** \brief Take the link for KISS (open) or give it back. */
void kiss_serial_open(bool open);

/**
 * \brief Bytes received from the host. Bit 8 marks a byte received with
 * a line error (framing, parity, break, overrun).
 *
 * @return number of entries written.
 */
size_t kiss_serial_read(uint16_t *buf, size_t cap);

/** \brief Queue bytes to the host; may drop them if the queue is full. */
void kiss_serial_write(const uint8_t *buf, size_t len);

/**
 * \brief Run the link at this rate (open link only; closing it gives the
 * console its own rate back).
 */
void kiss_serial_baud(uint32_t baud);

#ifdef __cplusplus
}
#endif

#endif /* KISS_TNC_H */
