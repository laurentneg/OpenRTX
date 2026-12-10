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
