/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "protocols/NXDN/nxdn_l3.h"
#include <string.h>

/*
 * Talker alias as Kenwood NX radios (and radios that copy them) send it
 * in a PROP_FORM message: MFID 0x68, then 0x82 0x04, then segment
 * number and segment count in one byte, then four bytes of text. The
 * last two bytes of the last segment are a check word of unknown
 * polynomial: not verified, each part has its own CRC on air.
 */
#define ALIAS_MFID 0x68
#define ALIAS_TAG1 0x82
#define ALIAS_TAG2 0x04

void nxdn_l3_reset(nxdn_l3_rx_t *rx)
{
    memset(rx, 0, sizeof(*rx));
}

static void alias_clear(nxdn_l3_rx_t *rx)
{
    memset(rx->al_raw, 0, sizeof(rx->al_raw));
    rx->al_seen = 0;
    rx->al_total = 0;
    rx->alias[0] = '\0';
}

static int alias_part(nxdn_l3_rx_t *rx, const uint8_t *l3)
{
    unsigned seg = (unsigned) (l3[4] >> 4);
    unsigned total = (unsigned) (l3[4] & 0x0f);
    unsigned len;
    unsigned i;
    unsigned n = 0;
    char out[NXDN_ALIAS_MAX + 1];

    if (seg < 1 || total < 1 || total > 4 || seg > total)
        return NXDN_L3_UNKNOWN;
    if (total != rx->al_total) {
        memset(rx->al_raw, 0, sizeof(rx->al_raw));
        rx->al_seen = 0;
        rx->al_total = (uint8_t) total;
    }
    memcpy(rx->al_raw + (seg - 1) * 4, l3 + 5, 4);
    rx->al_seen = (uint8_t) (rx->al_seen | (1u << (seg - 1)));
    if (rx->al_seen != (uint8_t) ((1u << total) - 1u))
        return 0;

    /* All segments: the text, without the two check bytes. */
    len = total * 4u - 2u;
    if (len > NXDN_ALIAS_MAX)
        len = NXDN_ALIAS_MAX;
    for (i = 0; i < len; i++) {
        uint8_t c = rx->al_raw[i];

        if (c == 0)
            break;
        out[n++] = (c >= 0x20 && c < 0x7f) ? (char) c : ' ';
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    {
        unsigned lead = 0;

        while (lead < n && out[lead] == ' ')
            lead++;
        memmove(out, out + lead, n - lead);
        n -= lead;
    }
    out[n] = '\0';
    if (n == 0)
        return 0;
    memcpy(rx->alias, out, n + 1);
    return NXDN_L3_ALIAS;
}

static int l3_message(nxdn_l3_rx_t *rx, const uint8_t *l3, size_t len)
{
    uint8_t type;
    uint16_t src;
    uint16_t dst;

    (void) len;
    type = (uint8_t) (l3[0] & 0x3f);
    switch (type) {
    case NXDN_MSG_VCALL:
    case NXDN_MSG_TX_REL:
        src = (uint16_t) ((l3[3] << 8) | l3[4]);
        dst = (uint16_t) ((l3[5] << 8) | l3[6]);
        if (src == 0)
            return 0;
        /* Another station, or a call after a release: a new call. */
        if (rx->ids && (rx->ended || src != rx->src))
            alias_clear(rx);
        rx->src = src;
        rx->dst = dst;
        rx->ids = 1;
        rx->ended = (type == NXDN_MSG_TX_REL);
        return NXDN_L3_IDS | (rx->ended ? NXDN_L3_END : 0);
    case NXDN_MSG_PROP_FORM:
        if (l3[1] == ALIAS_MFID && l3[2] == ALIAS_TAG1 &&
            l3[3] == ALIAS_TAG2) {
            /* An alias after a release belongs to the next call. */
            if (rx->ended) {
                alias_clear(rx);
                rx->ended = 0;
                rx->ids = 0;
            }
            return alias_part(rx, l3);
        }
        return NXDN_L3_UNKNOWN;
    default:
        return NXDN_L3_UNKNOWN;
    }
}

int nxdn_l3_message(nxdn_l3_rx_t *rx, const uint8_t *l3, size_t len)
{
    if (rx == NULL || l3 == NULL || len < 9)
        return 0;
    return l3_message(rx, l3, len) | NXDN_L3_MSG;
}

int nxdn_l3_sacch(nxdn_l3_rx_t *rx, uint8_t structure,
                  const uint8_t payload[3])
{
    unsigned part = 3u - (structure & 3u);
    unsigned b;

    if (rx == NULL || payload == NULL)
        return 0;
    if (part == 0) {
        memset(rx->sf, 0, sizeof(rx->sf));
        rx->sf_next = 0;
    } else if (part != rx->sf_next) {
        /* A part lost or out of order: wait for the next first part. */
        rx->sf_next = 0xff;
        return 0;
    }
    for (b = 0; b < 18; b++) {
        unsigned at = part * 18u + b;

        if (payload[b >> 3] & (uint8_t) (0x80u >> (b & 7)))
            rx->sf[at >> 3] = (uint8_t) (rx->sf[at >> 3] |
                                         (uint8_t) (0x80u >> (at & 7)));
    }
    rx->sf_next = (uint8_t) (part + 1u);
    if (part != 3)
        return 0;
    rx->sf_next = 0xff;
    return nxdn_l3_message(rx, rx->sf, sizeof(rx->sf));
}

unsigned nxdn_alias_encode(const char *alias, uint8_t msgs[4][9])
{
    uint8_t raw[16];
    size_t n = (alias != NULL) ? strlen(alias) : 0;
    unsigned total;
    unsigned s;

    if (n > NXDN_ALIAS_MAX)
        n = NXDN_ALIAS_MAX;
    memset(raw, 0, sizeof(raw));
    memcpy(raw, alias, n);
    /* Text plus the two check bytes, in 4-byte segments. */
    total = (unsigned) ((n + 2u + 3u) / 4u);
    if (total == 0)
        total = 1;
    for (s = 0; s < total; s++) {
        msgs[s][0] = NXDN_MSG_PROP_FORM;
        msgs[s][1] = ALIAS_MFID;
        msgs[s][2] = ALIAS_TAG1;
        msgs[s][3] = ALIAS_TAG2;
        msgs[s][4] = (uint8_t) (((s + 1u) << 4) | total);
        memcpy(&msgs[s][5], raw + s * 4u, 4);
    }
    return total;
}
