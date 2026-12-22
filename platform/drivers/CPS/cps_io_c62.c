/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../NVM/c62_chan_area.h"
#include "../NVM/c62_storage.h"
#include "../NVM/channels_c62.h"
#include "interfaces/cps_io.h"
#include "core/mem_list.h"
#include <string.h>

_Static_assert(MEM_CHANNELS == C62_CHAN_MAX,
               "the UI and the storage agree on the channel slots");

int cps_open(char *cps_name)
{
    (void)cps_name;
    c62_storage_load();
    return 0;
}

void cps_close()
{
    c62_storage_save();
    c62_channels_flush();
}

int cps_create(char *cps_name)
{
    (void)cps_name;

    c62_channels_clear();
    c62_channels_flush();
    return 0;
}

int cps_readContact(contact_t *contact, uint16_t pos)
{
    (void)contact;
    (void)pos;
    return -1;
}

int cps_readChannel(channel_t *channel, uint16_t pos)
{
    return c62_channels_read(pos, channel);
}

/* Quicker than reading the channel (core/mem_list.h). */
bool cps_channelExists(uint16_t pos)
{
    return c62_channels_used(pos);
}

int cps_readBankHeader(bankHdr_t *b_header, uint16_t pos)
{
    /* Single virtual bank listing all used channels. */
    if (b_header == NULL || pos != 0)
        return -1;

    memset(b_header, 0, sizeof(*b_header));
    strncpy(b_header->name, "All", CPS_STR_SIZE - 1);
    b_header->ch_count = c62_channels_count();
    return 0;
}

int cps_readBankData(uint16_t bank_pos, uint16_t pos)
{
    uint16_t seen = 0;

    if (bank_pos != 0)
        return -1;

    for (uint16_t i = 0; i < C62_CHAN_MAX; i++)
    {
        if (!c62_channels_used(i))
            continue;
        if (seen == pos)
            return (int)i;
        seen++;
    }
    return -1;
}

int cps_writeContact(contact_t contact, uint16_t pos)
{
    (void)contact;
    (void)pos;
    return -1;
}

int cps_writeChannel(channel_t channel, uint16_t pos)
{
    return c62_channels_write(pos, &channel);
}

int cps_writeBankHeader(bankHdr_t b_header, uint16_t pos)
{
    (void)b_header;
    (void)pos;
    return -1;
}

int cps_writeBankData(uint32_t ch, uint16_t bank_pos, uint16_t pos)
{
    (void)ch;
    (void)bank_pos;
    (void)pos;
    return -1;
}

int cps_insertContact(contact_t contact, uint16_t pos)
{
    (void)contact;
    (void)pos;
    return -1;
}

int cps_insertChannel(channel_t channel, uint16_t pos)
{
    return cps_writeChannel(channel, pos);
}

int cps_insertBankHeader(bankHdr_t b_header, uint16_t pos)
{
    (void)b_header;
    (void)pos;
    return -1;
}

int cps_insertBankData(uint32_t ch, uint16_t bank_pos, uint16_t pos)
{
    (void)ch;
    (void)bank_pos;
    (void)pos;
    return -1;
}

int cps_deleteContact(uint16_t pos)
{
    (void)pos;
    return -1;
}

int cps_deleteChannel(channel_t channel, uint16_t pos)
{
    (void)channel;

    return c62_channels_delete(pos);
}

int cps_deleteBankHeader(uint16_t pos)
{
    (void)pos;
    return -1;
}

int cps_deleteBankData(uint16_t bank_pos, uint16_t pos)
{
    (void)bank_pos;
    (void)pos;
    return -1;
}
