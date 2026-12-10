/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/mem_list.h"
#include "interfaces/cps_io.h"

memList_t mem_list;

static int channel_of(const memList_t *list, uint16_t sel)
{
    if (list->bank_enabled)
        return cps_readBankData(list->bank, sel);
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

        if (cps_readBankHeader(&hdr, bank) == -1)
            return 0;
        for (uint16_t i = 0; i < hdr.ch_count && list->count < MEM_LIST_MAX;
             i++)
        {
            int idx = cps_readBankData(bank, i);

            if (idx < 0 || cps_readChannel(&ch, (uint16_t)idx) == -1)
                continue;
            if (keep != NULL && !keep(&ch))
                continue;
            add(list, i, &ch, current, pos);
        }
        return list->count;
    }

    for (uint16_t i = 0; i < 1024 && list->count < MEM_LIST_MAX; i++)
    {
        if (cps_readChannel(&ch, i) == -1)
            break;
        if (keep != NULL && !keep(&ch))
            continue;
        add(list, i, &ch, current, pos);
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
