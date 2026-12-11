/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef NXDN_L3_H
#define NXDN_L3_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Layer 3 message types (6 bits, the top two are flags). */
#define NXDN_MSG_VCALL     0x01
#define NXDN_MSG_TX_REL    0x08
#define NXDN_MSG_PROP_FORM 0x3F

/* Talker alias: 14 characters, in up to four 4-byte segments + CRC. */
#define NXDN_ALIAS_MAX 14

/* nxdn_l3_message results, ORed. */
#define NXDN_L3_IDS     0x01    /* src and dst of the call */
#define NXDN_L3_ALIAS   0x02    /* alias complete */
#define NXDN_L3_END     0x04    /* TX_REL */
#define NXDN_L3_UNKNOWN 0x08    /* a message not decoded */
#define NXDN_L3_MSG     0x80    /* a whole message was read */

/**
 * Receive side of the NXDN layer 3: the SACCH superframe (four 18-bit
 * parts, structure 3, 2, 1, 0), the VCALL and TX_REL IDs, and the
 * Kenwood-style talker alias (PROP_FORM, MFID 0x68, 82 04, segment and
 * count, four characters). One per receiver, reset per call.
 */
typedef struct
{
    uint8_t  sf[9];             /* SACCH superframe being assembled */
    uint8_t  sf_next;           /* next part expected, 0..3 */
    uint16_t src;
    uint16_t dst;
    uint8_t  ids;               /* src and dst valid in this call */
    uint8_t  ended;             /* TX_REL seen: next VCALL is a new call */
    uint8_t  al_raw[16];
    uint8_t  al_seen;           /* segments received, bit n-1 */
    uint8_t  al_total;
    char     alias[NXDN_ALIAS_MAX + 1];
}
nxdn_l3_rx_t;

/** Forget everything heard: a new call or the carrier lost. */
void nxdn_l3_reset(nxdn_l3_rx_t *rx);

/**
 * One SACCH part of a superframe frame (LICH FCT 2 or 3). Parts must
 * come in order; a gap starts the message again. A complete message
 * goes to nxdn_l3_message.
 *
 * @return nxdn_l3_message's result for a complete message, else 0.
 */
int nxdn_l3_sacch(nxdn_l3_rx_t *rx, uint8_t structure,
                  const uint8_t payload[3]);

/**
 * A layer 3 message: 9 bytes from a SACCH superframe or 10 from a
 * FACCH1.
 *
 * @return NXDN_L3_* flags.
 */
int nxdn_l3_message(nxdn_l3_rx_t *rx, const uint8_t *l3, size_t len);

/**
 * The PROP_FORM messages that carry an alias, for transmit and tests.
 *
 * @param alias: up to 14 printable characters.
 * @param msgs: receives up to four 9-byte messages.
 * @return number of messages.
 */
unsigned nxdn_alias_encode(const char *alias, uint8_t msgs[4][9]);

#ifdef __cplusplus
}
#endif

#endif /* NXDN_L3_H */
