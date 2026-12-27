/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SCAN_AREA_C62_H
#define SCAN_AREA_C62_H

#include <stdint.h>
#include <string.h>
#include "core/scan_banks.h"
#include "core/scan_ranges.h"

/*
 * Banks as stored by the C62 (scan_ranges_c62.c). Parts were only ever
 * added at the end, so that an area written before reads with the new
 * ones empty: the first ten banks with their first 128 channels, the
 * channels after 128, then the banks from the eleventh on.
 */
#define SL_CH_FIRST   128u
#define SL_CH_MORE    (SCAN_BANK_CHANNELS - SL_CH_FIRST)
#define SL_BANK_FIRST 10
#define SL_BANK_MORE  (SCAN_BANK_MAX - SL_BANK_FIRST)

typedef struct
{
    char    label[SCAN_BANK_LABEL_LEN];
    uint8_t used;
    uint8_t flags;
    uint8_t ch[SL_CH_FIRST / 8];
}
__attribute__((packed)) slBank_t;

typedef struct
{
    slBank_t b[SL_BANK_FIRST];
    uint8_t  skip[SL_CH_FIRST / 8];
    uint8_t  flags;
    uint8_t  _spare[3];
}
__attribute__((packed)) slBanks_t;

typedef struct
{
    uint8_t ch[SL_BANK_FIRST][SL_CH_MORE / 8];
    uint8_t skip[SL_CH_MORE / 8];
}
__attribute__((packed)) slBanksMore_t;

typedef struct
{
    scanRangeTable_t ranges;
    slBanks_t        banks;               /* added after the ranges */
    slBanksMore_t    more;                /* added after the banks */
    scanBank_t       more2[SL_BANK_MORE]; /* added after: banks 11 to 32 */
}
__attribute__((packed)) slArea_t;

#ifndef __cplusplus
_Static_assert(sizeof(slBanks_t) == 300, "banks keep their stored layout");
_Static_assert(sizeof(scanBank_t) == 76, "banks keep their stored layout");
_Static_assert(SCAN_BANK_CHANNELS % 8 == 0 && SCAN_BANK_CHANNELS > SL_CH_FIRST,
               "bank bitmaps split in whole bytes");
#endif

static inline void sl_banks_to_ram(const slArea_t *a, scanBankTable_t *t)
{
    memset(t, 0, sizeof(*t));
    for (int i = 0; i < SL_BANK_FIRST; i++) {
        memcpy(t->b[i].label, a->banks.b[i].label, SCAN_BANK_LABEL_LEN);
        t->b[i].used = a->banks.b[i].used;
        t->b[i].flags = a->banks.b[i].flags;
        memcpy(t->b[i].ch, a->banks.b[i].ch, SL_CH_FIRST / 8);
        memcpy(t->b[i].ch + SL_CH_FIRST / 8, a->more.ch[i], SL_CH_MORE / 8);
    }
    memcpy(&t->b[SL_BANK_FIRST], a->more2, sizeof(a->more2));
    memcpy(t->skip, a->banks.skip, SL_CH_FIRST / 8);
    memcpy(t->skip + SL_CH_FIRST / 8, a->more.skip, SL_CH_MORE / 8);
    t->flags = a->banks.flags;
}

static inline void sl_banks_to_flash(const scanBankTable_t *t, slArea_t *a)
{
    memset(&a->banks, 0, sizeof(a->banks));
    memset(&a->more, 0, sizeof(a->more));
    for (int i = 0; i < SL_BANK_FIRST; i++) {
        memcpy(a->banks.b[i].label, t->b[i].label, SCAN_BANK_LABEL_LEN);
        a->banks.b[i].used = t->b[i].used;
        a->banks.b[i].flags = t->b[i].flags;
        memcpy(a->banks.b[i].ch, t->b[i].ch, SL_CH_FIRST / 8);
        memcpy(a->more.ch[i], t->b[i].ch + SL_CH_FIRST / 8, SL_CH_MORE / 8);
    }
    memcpy(a->more2, &t->b[SL_BANK_FIRST], sizeof(a->more2));
    memcpy(a->banks.skip, t->skip, SL_CH_FIRST / 8);
    memcpy(a->more.skip, t->skip + SL_CH_FIRST / 8, SL_CH_MORE / 8);
    a->banks.flags = t->flags;
}

/**
 * Bytes of the area to write. A firmware from before the eleventh bank
 * refuses a longer area and would lose its banks and scan ranges: the
 * end is left out as long as those banks are empty.
 */
static inline uint16_t sl_length(const slArea_t *a)
{
    const uint8_t *p = (const uint8_t *)a->more2;

    for (size_t i = 0; i < sizeof(a->more2); i++)
        if (p[i] != 0)
            return (uint16_t)sizeof(slArea_t);
    return (uint16_t)(sizeof(slArea_t) - sizeof(a->more2));
}

#endif /* SCAN_AREA_C62_H */
