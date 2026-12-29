/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mem_list.h"
#include "core/roam_chan.h"
#include "core/state.h"
#include "interfaces/cps_io.h"
#include <string.h>

memList_t mem_list;

#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
_Static_assert(SCAN_BANK_CHANNELS >= MEM_CHANNELS,
               "every channel can be in a bank");
#endif

#define MEM_SLOTS       MEM_CHANNELS
#define MEM_SLOTS_FIXED MEM_CHANNELS_FIXED

__attribute__((weak)) bool cps_channelExists(uint16_t pos)
{
    channel_t c;

    return cps_readChannel(&c, pos) == 0;
}

#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
/* Banks made on the radio, kept with the scan lists. */
static const scanBank_t *bank_at(uint16_t pos)
{
    uint8_t slot;

    if (pos >= SCAN_BANK_MAX)
        return NULL;
    slot = scan_banks_slot_at(&state.scan_banks, (uint8_t)pos);
    if (slot >= SCAN_BANK_MAX)
        return NULL;
    return &state.scan_banks.b[slot];
}

static bool channel_exists(uint16_t ch)
{
    return cps_channelExists(ch);
}

int mem_bankHeader(bankHdr_t *hdr, uint16_t pos)
{
    const scanBank_t *b = bank_at(pos);
    uint16_t n = 0;

    if (b == NULL || hdr == NULL)
        return -1;
    for (uint16_t i = 0; i < SCAN_BANK_CHANNELS; i++)
        if (scan_bank_has(b, i) && channel_exists(i))
            n++;
    memset(hdr, 0, sizeof(*hdr));
    scan_bank_label(b, hdr->name, sizeof(hdr->name));
    hdr->ch_count = n;
    return 0;
}

int mem_bankChannel(uint16_t bank, uint16_t pos)
{
    const scanBank_t *b = bank_at(bank);

    if (b == NULL)
        return -1;
    for (uint16_t i = 0; i < SCAN_BANK_CHANNELS; i++)
    {
        if (!scan_bank_has(b, i) || !channel_exists(i))
            continue;
        if (pos == 0)
            return (int)i;
        pos--;
    }
    return -1;
}

bool mem_bankHas(bool bank_enabled, uint16_t bank, uint16_t ch)
{
    const scanBank_t *b = bank_at(bank);

    if (!bank_enabled)
        return true;
    return b != NULL && scan_bank_has(b, ch);
}

int mem_bankIndex(bool bank_enabled, uint16_t bank, uint16_t ch)
{
    const scanBank_t *b = bank_at(bank);
    int rank = 0;

    if (!bank_enabled)
        return (int)ch;
    if (b == NULL || !scan_bank_has(b, ch) || !channel_exists(ch))
        return -1;
    for (uint16_t i = 0; i < ch; i++)
        if (scan_bank_has(b, i) && channel_exists(i))
            rank++;
    return rank;
}
#else
int mem_bankHeader(bankHdr_t *hdr, uint16_t pos)
{
    return cps_readBankHeader(hdr, pos);
}

int mem_bankChannel(uint16_t bank, uint16_t pos)
{
    return cps_readBankData(bank, pos);
}

bool mem_bankHas(bool bank_enabled, uint16_t bank, uint16_t ch)
{
    bankHdr_t hdr;

    if (!bank_enabled)
        return true;
    if (cps_readBankHeader(&hdr, bank) == -1)
        return false;
    for (uint16_t i = 0; i < hdr.ch_count; i++)
        if (cps_readBankData(bank, i) == (int)ch)
            return true;
    return false;
}

int mem_bankIndex(bool bank_enabled, uint16_t bank, uint16_t ch)
{
    bankHdr_t hdr;

    if (!bank_enabled)
        return (int)ch;
    if (cps_readBankHeader(&hdr, bank) == -1)
        return -1;
    for (uint16_t i = 0; i < hdr.ch_count; i++)
        if (cps_readBankData(bank, i) == (int)ch)
            return (int)i;
    return -1;
}
#endif

static int channel_of(const memList_t *list, uint16_t sel)
{
    if (list->bank_enabled)
        return mem_bankChannel(list->bank, sel);
    return sel;
}

static void add(memList_t *list, uint16_t sel, const channel_t *ch,
                uint16_t current, uint16_t *pos)
{
    if (sel == current)
        *pos = list->count;
    list->sel[list->count] = sel;
    list->freq[list->count] = ch->rx_frequency;
    list->mode[list->count] = ch->mode;
    list->count++;
}

uint16_t mem_list_build(memList_t *list, bool bank_enabled, uint16_t bank,
                        uint16_t current, uint16_t *pos,
                        bool (*keep)(const channel_t *ch))
{
    channel_t ch;
    uint16_t dummy;

    if (pos == NULL)
        pos = &dummy;
    *pos = 0;
    list->count = 0;
    list->bank_enabled = bank_enabled;
    list->bank = bank;

    if (bank_enabled)
    {
        bankHdr_t hdr = { 0 };

        if (mem_bankHeader(&hdr, bank) == -1)
            return 0;
        for (uint16_t i = 0; i < hdr.ch_count && list->count < MEM_LIST_MAX;
             i++)
        {
            int idx = mem_bankChannel(bank, i);

            if (idx < 0 || cps_readChannel(&ch, (uint16_t)idx) == -1)
                continue;
            if (scan_skip(&state.scan_banks, (uint16_t)idx) ||
                roam_chan_is(&ch))
                continue;
            if (keep != NULL && !keep(&ch))
                continue;
            add(list, i, &ch, current, pos);
        }
        return list->count;
    }

    for (uint16_t i = 0; i < MEM_SLOTS && list->count < MEM_LIST_MAX; i++)
    {
        if (cps_readChannel(&ch, i) == -1)
        {
            /* Fixed slots: an empty one is not the end of the list. */
            if (MEM_SLOTS_FIXED)
                continue;
            break;
        }
        if (scan_skip(&state.scan_banks, i) || roam_chan_is(&ch))
            continue;
        if (keep != NULL && !keep(&ch))
            continue;
        add(list, i, &ch, current, pos);
    }
    return list->count;
}

uint16_t mem_list_all(memList_t *list)
{
    channel_t ch;
    uint16_t pos;

    list->count = 0;
    list->bank_enabled = false;
    list->bank = 0;
    for (uint16_t i = 0; i < MEM_SLOTS && list->count < MEM_LIST_MAX; i++)
    {
        if (cps_readChannel(&ch, i) == -1)
        {
            if (MEM_SLOTS_FIXED)
                continue;
            break;
        }
        /* Its frequency is that of a channel of its bank */
        if (roam_chan_is(&ch))
            continue;
        add(list, i, &ch, 0xffff, &pos);
    }
    return list->count;
}

int mem_list_read(const memList_t *list, uint16_t pos, channel_t *ch)
{
    int idx;

    if (pos >= list->count)
        return -1;
    idx = channel_of(list, list->sel[pos]);
    if (idx < 0)
        return -1;
    return cps_readChannel(ch, (uint16_t)idx);
}
