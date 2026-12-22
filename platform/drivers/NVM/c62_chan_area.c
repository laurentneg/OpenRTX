/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "c62_chan_area.h"
#include <string.h>
#include "core/crc.h"

#define BODY_OFF sizeof(c62_chanHdr_t)

uint8_t c62_chan_group_count(uint8_t g)
{
    uint32_t first = (uint32_t)g * C62_CHAN_PER_PAGE;

    if (first >= C62_CHAN_MAX)
        return 0;
    if (C62_CHAN_MAX - first < C62_CHAN_PER_PAGE)
        return (uint8_t)(C62_CHAN_MAX - first);
    return (uint8_t)C62_CHAN_PER_PAGE;
}

static uint16_t body_len(uint8_t g)
{
    return (uint16_t)(C62_CHAN_USED_BYTES
                      + c62_chan_group_count(g) * sizeof(c62_chanRec_t));
}

static uint32_t page_off(uint8_t g, int page)
{
    return ((uint32_t)g * 2u + (uint32_t)page) * C62_CHAN_PAGE;
}

static bool bit(const uint8_t *map, uint16_t n)
{
    return (map[n / 8u] & (1u << (n % 8u))) != 0;
}

static void set_bit(uint8_t *map, uint16_t n, bool on)
{
    if (on)
        map[n / 8u] |= (uint8_t)(1u << (n % 8u));
    else
        map[n / 8u] &= (uint8_t) ~(1u << (n % 8u));
}

/* Used bits of group g, bit i for channel g * C62_CHAN_PER_PAGE + i. */
static void group_used(const c62_chanArea_t *a, uint8_t g, uint8_t *out)
{
    uint16_t first = (uint16_t)(g * C62_CHAN_PER_PAGE);

    memset(out, 0, C62_CHAN_USED_BYTES);
    for (uint8_t i = 0; i < c62_chan_group_count(g); i++)
        if (bit(a->used, (uint16_t)(first + i)))
            set_bit(out, i, true);
}

/* Header of page p of group g, valid or not. */
static bool read_hdr(const c62_chanFlash_t *fl, uint8_t g, int p,
                     c62_chanHdr_t *h)
{
    if (fl->read(fl->ctx, page_off(g, p), h, sizeof(*h)) != 0)
        return false;
    return memcmp(h->magic, "OCH1", 4) == 0 && h->seq != 0
        && h->seq != 0xFFFFFFFFu && h->group == g
        && h->count == c62_chan_group_count(g)
        && h->rec_size == sizeof(c62_chanRec_t)
        && h->version == C62_CHAN_VERSION && h->length == body_len(g);
}

/* Body of a page into a->page, checked against its header. */
static bool read_body(c62_chanArea_t *a, const c62_chanFlash_t *fl, uint8_t g,
                      int p, const c62_chanHdr_t *h)
{
    if (fl->read(fl->ctx, page_off(g, p) + BODY_OFF, a->page, h->length) != 0)
        return false;
    return crc_ccitt(a->page, h->length) == h->crc;
}

/* Group g from a->page into the RAM copy. */
static void take_body(c62_chanArea_t *a, uint8_t g)
{
    uint16_t first = (uint16_t)(g * C62_CHAN_PER_PAGE);
    uint8_t n = c62_chan_group_count(g);

    for (uint8_t i = 0; i < n; i++)
        set_bit(a->used, (uint16_t)(first + i), bit(a->page, i));
    memcpy(&a->rec[first], a->page + C62_CHAN_USED_BYTES,
           (size_t)n * sizeof(c62_chanRec_t));
}

static void empty(c62_chanArea_t *a)
{
    memset(a->used, 0, sizeof(a->used));
    memset(a->rec, 0, sizeof(a->rec));
}

static void store_rec(c62_chanRec_t *r, const channel_t *ch)
{
    c62_channel_store(&r->prefix, &r->dv, ch);
    r->identity = ch->identity;
}

void c62_chan_area_load(c62_chanArea_t *a, const c62_chanFlash_t *fl,
                        c62_chanLegacy_t legacy, void *lctx)
{
    empty(a);
    a->dirty = 0;
    a->migrated = false;

    for (uint8_t g = 0; g < C62_CHAN_GROUPS; g++) {
        c62_chanHdr_t h[2];
        bool ok[2];
        int best = -1;

        a->active[g] = -1;
        a->seq[g] = 0;
        for (int p = 0; p < 2; p++)
            ok[p] = read_hdr(fl, g, p, &h[p]);
        /* The newer page first, the older one if its body is bad. */
        for (int t = 0; t < 2 && best < 0; t++) {
            int p;

            if (ok[0] && ok[1])
                p = ((h[0].seq > h[1].seq) ? 0 : 1) ^ t;
            else if (t == 0 && (ok[0] || ok[1]))
                p = ok[0] ? 0 : 1;
            else
                break;
            if (read_body(a, fl, g, p, &h[p])) {
                take_body(a, g);
                best = p;
            }
        }
        if (best >= 0) {
            a->active[g] = (int8_t)best;
            a->seq[g] = h[best].seq;
        }
        /* A group whose pages are both bad is written again. */
        else if (g != 0)
            a->dirty |= 1u << g;
    }

    if (a->active[0] >= 0)
        return;

    /* Never written (or not to the end): start from the old storage. */
    empty(a);
    if (legacy != NULL) {
        for (uint16_t i = 0; i < C62_CHAN_LEGACY; i++) {
            channel_t ch;

            if (!legacy(i, &ch, lctx))
                continue;
            store_rec(&a->rec[i], &ch);
            set_bit(a->used, i, true);
        }
    }
    a->dirty = (C62_CHAN_GROUPS >= 32u) ? 0xFFFFFFFFu :
                                          ((1u << C62_CHAN_GROUPS) - 1u);
    a->migrated = true;
}

static bool readback_ok(const c62_chanFlash_t *fl, uint32_t off,
                        const uint8_t *src, size_t len)
{
    uint8_t buf[64];

    while (len != 0) {
        size_t n = len > sizeof(buf) ? sizeof(buf) : len;

        if (fl->read(fl->ctx, off, buf, n) != 0)
            return false;
        if (memcmp(buf, src, n) != 0)
            return false;
        off += (uint32_t)n;
        src += n;
        len -= n;
    }
    return true;
}

static int write_group(c62_chanArea_t *a, const c62_chanFlash_t *fl, uint8_t g)
{
    int p = (a->active[g] == 0) ? 1 : 0;
    uint32_t off = page_off(g, p);
    uint16_t len = body_len(g);
    size_t padded = ((size_t)len + 3u) & ~(size_t)3u;
    uint16_t first = (uint16_t)(g * C62_CHAN_PER_PAGE);
    c62_chanHdr_t h;

    memset(a->page, 0xFF, padded);
    group_used(a, g, a->page);
    memcpy(a->page + C62_CHAN_USED_BYTES, &a->rec[first],
           (size_t)c62_chan_group_count(g) * sizeof(c62_chanRec_t));

    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "OCH1", 4);
    h.seq = a->seq[g] + 1u;
    if (h.seq == 0 || h.seq == 0xFFFFFFFFu)
        h.seq = 1;
    h.group = g;
    h.count = c62_chan_group_count(g);
    h.rec_size = (uint8_t)sizeof(c62_chanRec_t);
    h.version = C62_CHAN_VERSION;
    h.length = len;
    h.crc = crc_ccitt(a->page, len);

    if (fl->erase(fl->ctx, off, C62_CHAN_PAGE) != 0)
        return -1;
    if (fl->write(fl->ctx, off + BODY_OFF, a->page, padded) != 0)
        return -1;
    if (fl->write(fl->ctx, off, &h, sizeof(h)) != 0)
        return -1;
    if (!readback_ok(fl, off, (const uint8_t *)&h, sizeof(h))
        || !readback_ok(fl, off + BODY_OFF, a->page, len))
        return -1;

    a->active[g] = (int8_t)p;
    a->seq[g] = h.seq;
    return 0;
}

int c62_chan_area_flush(c62_chanArea_t *a, const c62_chanFlash_t *fl)
{
    int ret = 0;

    for (int g = (int)C62_CHAN_GROUPS - 1; g >= 0; g--) {
        if ((a->dirty & (1u << g)) == 0)
            continue;
        /* Group 0 marks a finished migration: only once the rest is in. */
        if (g == 0 && a->migrated && (a->dirty & ~1u) != 0)
            return -1;
        if (write_group(a, fl, (uint8_t)g) == 0)
            a->dirty &= ~(1u << g);
        else
            ret = -1;
    }
    if (a->dirty == 0)
        a->migrated = false;
    return ret;
}

bool c62_chan_area_used(const c62_chanArea_t *a, uint16_t pos)
{
    return pos < C62_CHAN_MAX && bit(a->used, pos);
}

int c62_chan_area_get(const c62_chanArea_t *a, uint16_t pos, channel_t *ch)
{
    if (!c62_chan_area_used(a, pos))
        return -1;
    c62_channel_load(ch, &a->rec[pos].prefix, &a->rec[pos].dv);
    ch->identity = a->rec[pos].identity;
    return 0;
}

int c62_chan_area_set(c62_chanArea_t *a, uint16_t pos, const channel_t *ch)
{
    c62_chanRec_t r;

    if (pos >= C62_CHAN_MAX)
        return -1;
    memset(&r, 0, sizeof(r));
    store_rec(&r, ch);
    if (bit(a->used, pos) && memcmp(&r, &a->rec[pos], sizeof(r)) == 0)
        return 0;
    a->rec[pos] = r;
    set_bit(a->used, pos, true);
    a->dirty |= 1u << (pos / C62_CHAN_PER_PAGE);
    return 0;
}

int c62_chan_area_delete(c62_chanArea_t *a, uint16_t pos)
{
    if (pos >= C62_CHAN_MAX)
        return -1;
    if (!bit(a->used, pos))
        return 0;
    set_bit(a->used, pos, false);
    memset(&a->rec[pos], 0, sizeof(a->rec[pos]));
    a->dirty |= 1u << (pos / C62_CHAN_PER_PAGE);
    return 0;
}

void c62_chan_area_clear(c62_chanArea_t *a)
{
    for (uint16_t i = 0; i < C62_CHAN_MAX; i++)
        c62_chan_area_delete(a, i);
}

uint16_t c62_chan_area_count(const c62_chanArea_t *a)
{
    uint16_t n = 0;

    for (uint16_t i = 0; i < C62_CHAN_MAX; i++)
        if (bit(a->used, i))
            n++;
    return n;
}
