/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/scan_banks.h"
#include <string.h>

uint8_t scan_banks_count(const scanBankTable_t *t)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        if (t->b[i].used)
            n++;
    return n;
}

uint8_t scan_banks_slot_at(const scanBankTable_t *t, uint8_t pos)
{
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
    {
        if (!t->b[i].used)
            continue;
        if (pos == 0)
            return i;
        pos--;
    }
    return SCAN_BANK_MAX;
}

uint8_t scan_banks_row_of(const scanBankTable_t *t, uint8_t slot)
{
    uint8_t row = 0;

    for (uint8_t i = 0; i < SCAN_BANK_MAX && i < slot; i++)
        if (t->b[i].used)
            row++;
    return row;
}

uint8_t scan_banks_free_slot(const scanBankTable_t *t)
{
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        if (!t->b[i].used)
            return i;
    return SCAN_BANK_MAX;
}

static bool bit(const uint8_t *map, uint16_t n)
{
    if (n >= SCAN_BANK_CHANNELS)
        return false;
    return (map[n / 8] & (1u << (n % 8))) != 0;
}

static void set_bit(uint8_t *map, uint16_t n, bool on)
{
    if (n >= SCAN_BANK_CHANNELS)
        return;
    if (on)
        map[n / 8] |= (uint8_t)(1u << (n % 8));
    else
        map[n / 8] &= (uint8_t)~(1u << (n % 8));
}

bool scan_bank_has(const scanBank_t *b, uint16_t ch)
{
    return b->used && bit(b->ch, ch);
}

void scan_bank_set(scanBank_t *b, uint16_t ch, bool in)
{
    set_bit(b->ch, ch, in);
}

uint16_t scan_bank_size(const scanBank_t *b)
{
    uint16_t n = 0;

    for (uint16_t i = 0; i < SCAN_BANK_CHANNELS; i++)
        if (bit(b->ch, i))
            n++;
    return n;
}

uint16_t scan_banks_of(const scanBankTable_t *t, uint16_t ch)
{
    uint16_t mask = 0;

    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        if (scan_bank_has(&t->b[i], ch))
            mask |= (uint16_t)(1u << i);
    return mask;
}

void scan_banks_set_of(scanBankTable_t *t, uint16_t ch, uint16_t mask)
{
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        if (t->b[i].used)
            set_bit(t->b[i].ch, ch, (mask & (1u << i)) != 0);
}

bool scan_skip(const scanBankTable_t *t, uint16_t ch)
{
    return bit(t->skip, ch);
}

void scan_set_skip(scanBankTable_t *t, uint16_t ch, bool skip)
{
    set_bit(t->skip, ch, skip);
}

void scan_banks_forget(scanBankTable_t *t, uint16_t ch)
{
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        set_bit(t->b[i].ch, ch, false);
    set_bit(t->skip, ch, false);
}

/* Codes in the order shown, and their values. */
static const uint8_t  roam_order[SCAN_BANK_ROAM_CODES] = { 0, 2, 1, 3, 4 };
static const uint32_t roam_ms[SCAN_BANK_ROAM_CODES] = {
    0, 30000, 15000, 60000, 120000
};
static const uint8_t  weak_order[SCAN_BANK_WEAK_CODES] = { 4, 3, 0, 1, 2 };
static const int16_t  weak_dbm[SCAN_BANK_WEAK_CODES] = {
    -110, -105, -100, -115, -120
};

uint8_t scan_bank_roam(const scanBank_t *b)
{
    uint8_t c = b->flags & SCAN_BANK_ROAM_MASK;

    /* A code this firmware does not know is no roaming. */
    return (c < SCAN_BANK_ROAM_CODES) ? c : 0;
}

void scan_bank_set_roam(scanBank_t *b, uint8_t code)
{
    if (code >= SCAN_BANK_ROAM_CODES)
        code = 0;
    b->flags = (uint8_t)((b->flags & ~SCAN_BANK_ROAM_MASK) | code);
}

uint32_t scan_bank_roam_ms(uint8_t code)
{
    return (code < SCAN_BANK_ROAM_CODES) ? roam_ms[code] : 0;
}

static uint8_t next_in(const uint8_t *order, uint8_t n, uint8_t code,
                       int dir)
{
    uint8_t i = 0;

    while (i < n && order[i] != code)
        i++;
    if (i >= n)
        i = 0;
    i = (uint8_t)((i + n + (dir < 0 ? -1 : 1)) % n);
    return order[i];
}

uint8_t scan_bank_roam_next(uint8_t code, int dir)
{
    return next_in(roam_order, SCAN_BANK_ROAM_CODES, code, dir);
}

uint8_t scan_bank_weak(const scanBank_t *b)
{
    uint8_t c = (uint8_t)(b->flags >> SCAN_BANK_WEAK_SHIFT);

    return (c < SCAN_BANK_WEAK_CODES) ? c : 0;
}

void scan_bank_set_weak(scanBank_t *b, uint8_t code)
{
    if (code >= SCAN_BANK_WEAK_CODES)
        code = 0;
    b->flags = (uint8_t)((b->flags & SCAN_BANK_ROAM_MASK) |
                         (code << SCAN_BANK_WEAK_SHIFT));
}

int16_t scan_bank_weak_dbm(uint8_t code)
{
    return weak_dbm[(code < SCAN_BANK_WEAK_CODES) ? code : 0];
}

uint8_t scan_bank_weak_next(uint8_t code, int dir)
{
    return next_in(weak_order, SCAN_BANK_WEAK_CODES, code, dir);
}

uint8_t scan_banks_roam_slot(const scanBankTable_t *t, uint16_t ch,
                             uint8_t sel_slot)
{
    if (sel_slot < SCAN_BANK_MAX)
    {
        const scanBank_t *b = &t->b[sel_slot];

        if (scan_bank_roam(b) != 0 && scan_bank_has(b, ch))
            return sel_slot;
        return SCAN_BANK_MAX;
    }
    for (uint8_t i = 0; i < SCAN_BANK_MAX; i++)
        if (scan_bank_roam(&t->b[i]) != 0 && scan_bank_has(&t->b[i], ch))
            return i;
    return SCAN_BANK_MAX;
}

void scan_bank_label(const scanBank_t *b, char *buf, size_t len)
{
    size_t n = strnlen(b->label, SCAN_BANK_LABEL_LEN);

    if (len == 0)
        return;
    if (n > len - 1)
        n = len - 1;
    memcpy(buf, b->label, n);
    buf[n] = '\0';
}

/* Platforms without a storage for them keep them in RAM. */
__attribute__((weak)) int nvm_readScanBanks(scanBankTable_t *t)
{
    (void)t;
    return -1;
}

__attribute__((weak)) int nvm_writeScanBanks(const scanBankTable_t *t)
{
    (void)t;
    return -1;
}
