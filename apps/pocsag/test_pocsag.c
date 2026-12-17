/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Host test of the POCSAG receiver: pages are encoded, sent as 2-FSK
 * samples at 48 kHz (as the C62 discriminator gives them: an offset,
 * noise, a clock off by 0.3 %, both polarities), averaged to 24 kHz as
 * the app does, and must come out whole.
 *
 *   cc -O2 -I. -o test_pocsag test_pocsag.c pocsag.c && ./test_pocsag
 */

#include "pocsag.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FS_IN 48000.0

typedef struct {
    uint32_t ric;
    uint8_t func;
    const char *text; /* NULL: tone only */
    bool alpha;
} page_t;

static uint32_t words[4096];
static int nwords;
static pocsag_msg_t got[32];
static int ngot;

static void heard(const pocsag_msg_t *m, void *ctx)
{
    (void)ctx;
    if (ngot < 32)
        got[ngot++] = *m;
}

/* Message bits of a page, 20 per codeword, LSB first per character. */
static int msg_words(const page_t *p, uint32_t *out)
{
    static uint8_t bits[2048];
    int nb = 0, n = 0;

    if (p->text == NULL)
        return 0;
    for (const char *s = p->text; *s; s++) {
        unsigned v, w;

        if (p->alpha) {
            v = (unsigned char)*s;
            w = 7;
        } else {
            const char *tab = "0123456789*U -)(";
            v = (unsigned)(strchr(tab, *s) - tab);
            w = 4;
        }
        for (unsigned k = 0; k < w; k++)
            bits[nb++] = (v >> k) & 1u;
    }
    if (p->alpha) /* EOT */
        for (unsigned k = 0; k < 7; k++)
            bits[nb++] = (0x04u >> k) & 1u;
    while (nb % 20) { /* pad: NUL, or spaces (0xC) */
        bits[nb] = p->alpha ? 0 : ((0xCu >> (nb % 4)) & 1u);
        nb++;
    }
    for (int i = 0; i < nb; i += 20) {
        uint32_t d = 1u << 20; /* message flag */

        for (int k = 0; k < 20; k++)
            d |= (uint32_t)bits[i + k] << (19 - k);
        out[n++] = pocsag_encode(d);
    }
    return n;
}

/* Preamble, then batches holding the pages in their frames. */
static void build(const page_t *pages, int np)
{
    uint32_t batch[16];
    int slot = 16; /* codewords filled in the batch */
    int pi = 0;
    uint32_t mw[256];
    int nmw = 0, mi = 0;

    nwords = 0;
    for (;;) {
        if (slot == 16) {
            if (pi >= np && mi >= nmw)
                break;
            for (int i = 0; i < 16; i++)
                batch[i] = POCSAG_IDLE;
            slot = 0;
        }
        if (mi < nmw) {
            batch[slot++] = mw[mi++];
        } else if (pi < np) {
            const page_t *p = &pages[pi];
            int frame = (int)(p->ric & 7u);

            if (slot > frame * 2) {
                slot = 16; /* next batch */
            } else {
                uint32_t a = ((p->ric >> 3) << 2) | p->func;

                slot = frame * 2;
                batch[slot++] = pocsag_encode(a << 0);
                nmw = msg_words(p, mw);
                mi = 0;
                pi++;
            }
        } else {
            slot = 16;
        }
        if (slot == 16 || (pi >= np && mi >= nmw)) {
            words[nwords++] = POCSAG_SYNC;
            for (int i = 0; i < 16; i++)
                words[nwords++] = batch[i];
            slot = 16;
        }
    }
    /* A last idle batch, as transmitters send. */
    words[nwords++] = POCSAG_SYNC;
    for (int i = 0; i < 16; i++)
        words[nwords++] = POCSAG_IDLE;
}

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0);
    double v = (rand() + 1.0) / (RAND_MAX + 2.0);

    return sqrt(-2.0 * log(u)) * cos(2 * M_PI * v);
}

/* Send preamble + words at baud; noise as a fraction of the tone. */
static void send(pocsag_rx_t *rx, int nrx, double baud, bool invert,
                 double noise, int flip_every)
{
    const double amp = 6000.0, offset = 1500.0;
    double t = 0, spb = FS_IN / (baud * 1.003);
    int16_t half = 0;
    bool have = false;
    int nbits = 576 + nwords * 32 + 64;
    double lp = 0;

    for (int b = 0; b < nbits; b++) {
        int bit;

        if (b < 576)
            bit = (b & 1) ? 0 : 1;
        else if (b < 576 + nwords * 32) {
            int i = b - 576;

            bit = (words[i / 32] >> (31 - i % 32)) & 1u;
            if (flip_every && (i % flip_every) == 7)
                bit ^= 1;
        } else
            bit = rand() & 1;
        if (invert)
            bit ^= 1;
        for (t += spb; t >= 1.0; t -= 1.0) {
            double target = (bit ? -amp : amp) + offset;
            int16_t x;

            lp += (target - lp) * 0.35; /* receiver bandwidth */
            x = (int16_t)(lp + noise * amp * gauss());
            if (!have) {
                half = x;
                have = true;
                continue;
            }
            have = false;
            for (int r = 0; r < nrx; r++)
                pocsag_push(&rx[r], (int16_t)((half + x) / 2));
        }
    }
}

static int check(const page_t *pages, int np, const char *what)
{
    int bad = 0;

    if (ngot != np) {
        printf("FAIL %s: %d messages, expected %d\n", what, ngot, np);
        for (int i = 0; i < ngot; i++)
            printf("   got %lu F%u '%s'\n", (unsigned long)got[i].ric,
                   got[i].func, got[i].text);
        return 1;
    }
    for (int i = 0; i < np; i++) {
        const char *want = pages[i].text ? pages[i].text : "";

        if (got[i].ric != pages[i].ric || got[i].func != pages[i].func
            || strcmp(got[i].text, want) != 0) {
            printf("FAIL %s: #%d got %lu F%u '%s', expected %lu F%u '%s'\n",
                   what, i, (unsigned long)got[i].ric, got[i].func, got[i].text,
                   (unsigned long)pages[i].ric, pages[i].func, want);
            bad = 1;
        }
    }
    if (!bad)
        printf("ok   %s\n", what);
    return bad;
}

int main(void)
{
    static const page_t pages[] = {
        { 1234567, 3, "Hello from OpenRTX C62 POCSAG app", true },
        { 1234560, 0, "0612345678", false },
        { 8, 2, NULL, true },
        { 2097151, 3, "Fire alarm building B, level 2 - test", true },
        { 1500000, 3,
          "Long page over several batches: the quick brown fox jumps over "
          "the lazy dog, 0123456789, the quick brown fox jumps over the "
          "lazy dog again, and a last sentence to pass 200 characters.",
          true },
    };
    const int np = sizeof(pages) / sizeof(pages[0]);
    static const uint16_t bauds[] = { 512, 1200, 2400 };
    pocsag_rx_t rx[3];
    int fails = 0;
    char what[80];

    /* Codeword correction */
    for (int k = 0; k < 2000; k++) {
        uint32_t d = (uint32_t)rand() & 0x1FFFFFu;
        uint32_t cw = pocsag_encode(d), e = cw;
        int i = rand() % 32, j = rand() % 32;

        e ^= 1u << i;
        if (j != i)
            e ^= 1u << j;
        if (pocsag_correct(&e) < 0 || e != cw) {
            printf("FAIL correction %08x bits %d %d\n", cw, i, j);
            fails++;
            break;
        }
    }
    if (!fails)
        printf("ok   BCH(31,21) corrects 2 bits\n");

    build(pages, np);
    for (int bi = 0; bi < 3; bi++) {
        for (int inv = 0; inv < 2; inv++) {
            for (int nz = 0; nz < 2; nz++) {
                memset(rx, 0, sizeof(rx));
                for (int r = 0; r < 3; r++)
                    pocsag_init(&rx[r], bauds[r], 24000, heard, NULL);
                ngot = 0;
                send(rx, 3, bauds[bi], inv, nz ? 0.35 : 0.05, nz ? 97 : 0);
                snprintf(what, sizeof(what), "%u baud%s%s", bauds[bi],
                         inv ? ", inverted" : "",
                         nz ? ", noise and bit errors" : "");
                fails += check(pages, np, what);
            }
        }
    }

    /* One message codeword beyond repair: '?' there, the rest kept. */
    {
        int k = 0, hit = 0;

        build(pages, np);
        for (int i = 0, seen = 0; i < nwords; i++) {
            if (words[i] & 0x80000000u) {
                if (++seen == 3) { /* the third message word */
                    k = i;
                    break;
                }
            }
        }
        words[k] ^= 0x80000000u >> 3 | 0x00100000u | 0x00000400u;
        words[k] ^= 0x00002000u;
        memset(rx, 0, sizeof(rx));
        for (int r = 0; r < 3; r++)
            pocsag_init(&rx[r], bauds[r], 24000, heard, NULL);
        ngot = 0;
        send(rx, 3, 1200, false, 0.05, 0);
        if (ngot == np) {
            const char *w = pages[0].text, *g = got[0].text;

            hit = strlen(g) == strlen(w);
            for (size_t i = 0; hit && w[i]; i++)
                if (g[i] != w[i] && g[i] != '?')
                    hit = 0;
            hit = hit && strchr(g, '?') != NULL;
            hit = hit && strcmp(got[1].text, pages[1].text) == 0;
        }
        if (!hit) {
            printf("FAIL damaged word: %d messages, '%s'\n", ngot,
                   ngot ? got[0].text : "");
            fails++;
        } else {
            printf("ok   damaged word shows as '?': %s\n", got[0].text);
        }
        build(pages, np);
    }

    /* Noise alone: no message. */
    memset(rx, 0, sizeof(rx));
    for (int r = 0; r < 3; r++)
        pocsag_init(&rx[r], bauds[r], 24000, heard, NULL);
    ngot = 0;
    for (long i = 0; i < 24000L * 300; i++)
        for (int r = 0; r < 3; r++)
            pocsag_push(&rx[r], (int16_t)(4000 * gauss()));
    if (ngot != 0) {
        printf("FAIL noise: %d messages in 5 min\n", ngot);
        fails++;
    } else {
        printf("ok   5 minutes of noise, no message\n");
    }

    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
