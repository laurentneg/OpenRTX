/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan_ranges.h"
#include "core/freq_step.h"
#include <string.h>

static void preset(scanRange_t *r, const char *label, uint32_t lo,
                   uint32_t hi, uint32_t step)
{
    memset(r, 0, sizeof(*r));
    memcpy(r->label, label, strnlen(label, SCAN_RANGE_LABEL_LEN));
    r->used = 1;
    r->lo = lo;
    r->hi = hi;
    r->step = step;
}

void scan_ranges_defaults(scanRangeTable_t *t)
{
    memset(t, 0, sizeof(*t));
    preset(&t->r[0], "2 m", 144000000u, 146000000u, 12500u);
    preset(&t->r[1], "70 cm", 430000000u, 440000000u, 12500u);
    preset(&t->r[2], "Air", 118000000u, 137000000u, 25000u);
    preset(&t->r[3], "PMR446", 446006250u, 446193750u, 12500u);
    preset(&t->r[4], "Marine VHF", 156000000u, 162025000u, 25000u);
    t->def = 0;
    t->flags = SCAN_RANGES_VALID;
}

uint8_t scan_ranges_count(const scanRangeTable_t *t)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < SCAN_RANGE_MAX; i++)
        if (t->r[i].used)
            n++;
    return n;
}

uint8_t scan_ranges_slot_at(const scanRangeTable_t *t, uint8_t pos)
{
    for (uint8_t i = 0; i < SCAN_RANGE_MAX; i++)
    {
        if (!t->r[i].used)
            continue;
        if (pos == 0)
            return i;
        pos--;
    }
    return SCAN_RANGE_MAX;
}

uint8_t scan_ranges_row_of(const scanRangeTable_t *t, uint8_t slot)
{
    uint8_t row = 0;

    for (uint8_t i = 0; i < SCAN_RANGE_MAX && i < slot; i++)
        if (t->r[i].used)
            row++;
    return row;
}

uint8_t scan_ranges_free_slot(const scanRangeTable_t *t)
{
    for (uint8_t i = 0; i < SCAN_RANGE_MAX; i++)
        if (!t->r[i].used)
            return i;
    return SCAN_RANGE_MAX;
}

uint8_t scan_ranges_cycle(const scanRangeTable_t *t, uint8_t sel, bool up)
{
    /* Selections 0 (None) .. SCAN_RANGE_MAX, skipping unusable slots. */
    for (uint8_t k = 0; k <= SCAN_RANGE_MAX; k++)
    {
        if (up)
            sel = (uint8_t)((sel + 1) % (SCAN_RANGE_MAX + 1));
        else
            sel = (uint8_t)((sel + SCAN_RANGE_MAX) % (SCAN_RANGE_MAX + 1));
        if (sel == 0 || scan_range_ok(&t->r[sel - 1]))
            return sel;
    }
    return 0;
}

bool scan_range_ok(const scanRange_t *r)
{
    return r->used && r->lo < r->hi;
}

void scan_range_label(const scanRange_t *r, char *buf, size_t len)
{
    size_t n = strnlen(r->label, SCAN_RANGE_LABEL_LEN);

    if (len == 0)
        return;
    if (n > len - 1)
        n = len - 1;
    memcpy(buf, r->label, n);
    buf[n] = '\0';
}

uint16_t scan_range_entries(uint32_t lo, uint32_t hi, uint32_t step)
{
    uint32_t n;

    if (step == 0 || hi < lo)
        return 0;
    n = freq_step_fit(step, hi - lo) + 1;
    return (uint16_t)((n > 65535u) ? 65535u : n);
}

/* Most steps on both sides of the VFO: the entries fit in 16 bits. */
#define LIST_STEPS 65534u

static uint32_t span(uint32_t step, uint32_t n)
{
    return (uint32_t)freq_step_span(step, (int32_t)n);
}

void scan_range_list(struct scanVfoList *l, const scanRange_t *r, uint32_t f,
                     uint32_t step, bool (*allowed)(uint32_t hz, bool ext),
                     bool extended)
{
    uint32_t hi;

    if (r != NULL) {
        if (r->step != 0)
            step = r->step;
        l->lo = r->lo;
        hi = r->hi;
        l->total = scan_range_entries(l->lo, hi, step);
    } else {
        uint32_t below = 0;
        uint32_t above = 0;

        while (below < LIST_STEPS && f > span(step, below + 1)
               && allowed(f - span(step, below + 1), extended))
            below++;
        while (above < LIST_STEPS
               && allowed(f + span(step, above + 1), extended))
            above++;
        /* Too many for a list: those nearest to the VFO on each side. */
        if (below + above > LIST_STEPS) {
            if (above < LIST_STEPS / 2)
                below = LIST_STEPS - above;
            else if (below < LIST_STEPS / 2)
                above = LIST_STEPS - below;
            else
                below = above = LIST_STEPS / 2;
        }
        l->lo = f - span(step, below);
        hi = f + span(step, above);
        l->total = (uint16_t)(below + above + 1);
    }

    l->step = step;
    /* The first entry above f, the start after the end. */
    if (f >= l->lo && f < hi && l->total > 0)
        l->first = (uint16_t)((freq_step_fit(step, f - l->lo) + 1)
                              % l->total);
    else
        l->first = 0;
}

/* Platforms without a storage for them keep the presets in RAM. */
__attribute__((weak)) int nvm_readScanRanges(scanRangeTable_t *t)
{
    (void)t;
    return -1;
}

__attribute__((weak)) int nvm_writeScanRanges(const scanRangeTable_t *t)
{
    (void)t;
    return -1;
}
