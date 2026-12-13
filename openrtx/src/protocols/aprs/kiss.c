/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 * SPDX-FileCopyrightText: Copyright 2026 Johan Denoyer (F4WAT)
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * KISS in and out, as kissByte() and kissSend() of the UV-K1/K5 KISS TNC
 * app (App/apps/kisstnc/kisstnc_app.c, Apache-2.0).
 */

#include "protocols/aprs/kiss.h"
#include <string.h>

#define K_DATA 0u
#define K_TXDELAY 1u
#define K_P 2u

void kiss_init(kiss_rx_t *k)
{
    memset(k, 0, sizeof(*k));
    k->flags = KISS_TXDELAY_DEF;
    k->persist = KISS_P_DEF;
    k->in = true; /* a first frame without its leading FEND still parses */
}

bool kiss_byte(kiss_rx_t *k, uint8_t b)
{
    if (b == KISS_FEND) {
        bool got = false;

        if (k->in && k->len > 1u) {
            uint8_t cmd = (uint8_t)(k->buf[0] & 0x0Fu), v = k->buf[1];

            if (cmd == K_DATA) {
                if (k->len >= 16u) {
                    k->ready = true;
                    got = true;
                }
            } else if (cmd == K_TXDELAY) {
                uint32_t f = v + (v >> 1u);

                k->flags = (uint8_t)(f < 8u ? 8u : f > 255u ? 255u : f);
            } else if (cmd == K_P) {
                k->persist = v;
            }
        }
        k->in = !k->ready;
        k->esc = false;
        if (!k->ready)
            k->len = 0;
        return got;
    }
    if (!k->in)
        return false;
    if (k->esc) {
        k->esc = false;
        if (b == KISS_TFEND) {
            b = KISS_FEND;
        } else if (b == KISS_TFESC) {
            b = KISS_FESC;
        } else {
            k->in = false;
            return false;
        }
    } else if (b == KISS_FESC) {
        k->esc = true;
        return false;
    }
    if (k->len >= AX25_FRAME_MAX - 2u) { /* room for the FCS */
        k->in = false;
        return false;
    }
    k->buf[k->len++] = b;
    return false;
}

bool ax25_tx_sane(const uint8_t *f, uint16_t n)
{
    uint16_t e;

    /* Destination, source, control and PID at least. */
    if (f == NULL || n < 16u)
        return false;
    for (e = 6; e < 70u && e < n; e += 7)
        if (f[e] & 1u)
            break;
    /* The end in the source address or a digipeater, then control. */
    if (e < 13u || e >= 70u || e + 1u >= n)
        return false;
    for (uint16_t i = 0; i < e; i++)
        if ((i % 7u) != 6u && (f[i] & 1u))
            return false;
    return true;
}

void kiss_abort(kiss_rx_t *k)
{
    if (k->ready)
        return;
    k->in = false;
    k->esc = false;
    k->len = 0;
}

void kiss_done(kiss_rx_t *k)
{
    k->ready = false;
    k->in = false;
    k->esc = false;
    k->len = 0;
}

size_t kiss_encode(const uint8_t *f, uint16_t n, uint8_t *out, size_t cap)
{
    size_t w = 0;

    if (cap < 2u * (size_t)n + 3u)
        return 0;
    out[w++] = KISS_FEND;
    out[w++] = K_DATA;
    for (uint16_t i = 0; i < n; i++) {
        uint8_t b = f[i];

        if (b == KISS_FEND) {
            out[w++] = KISS_FESC;
            b = KISS_TFEND;
        } else if (b == KISS_FESC) {
            out[w++] = KISS_FESC;
            b = KISS_TFESC;
        }
        out[w++] = b;
    }
    out[w++] = KISS_FEND;
    return w;
}
