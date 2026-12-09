/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "../NVM/c62_storage.h"
#include "../NVM/identities_c62.h"
#include "interfaces/cps_io.h"
#include <string.h>

int cps_open(char *cps_name)
{
    (void)cps_name;
    c62_storage_load();
    return 0;
}

void cps_close()
{
    c62_storage_save();
}

int cps_create(char *cps_name)
{
    (void)cps_name;

    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    memset(s->channel_used, 0, sizeof(s->channel_used));
    memset(s->channels, 0, sizeof(s->channels));
    memset(s->ch_dv, 0, sizeof(s->ch_dv));
    c62_storage_mark_dirty_held();
    c62_storage_unlock();
    return c62_storage_save();
}

int cps_readContact(contact_t *contact, uint16_t pos)
{
    (void)contact;
    (void)pos;
    return -1;
}

int cps_readChannel(channel_t *channel, uint16_t pos)
{
    if (channel == NULL || pos >= C62_CH_COUNT)
        return -1;

    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    if (!s->channel_used[pos])
    {
        c62_storage_unlock();
        return -1;
    }

    c62_channel_load(channel, &s->channels[pos], &s->ch_dv[pos]);
    c62_storage_unlock();
    channel->identity = c62_identityChannel(pos);
    return 0;
}

int cps_readBankHeader(bankHdr_t *b_header, uint16_t pos)
{
    /* Single virtual bank listing all used channels. */
    if (b_header == NULL || pos != 0)
        return -1;

    c62_storage_t *s = c62_storage_get();
    uint16_t count = 0;

    c62_storage_lock();
    for (uint16_t i = 0; i < C62_CH_COUNT; i++)
    {
        if (s->channel_used[i])
            count++;
    }
    c62_storage_unlock();

    memset(b_header, 0, sizeof(*b_header));
    strncpy(b_header->name, "All", CPS_STR_SIZE - 1);
    b_header->ch_count = count;
    return 0;
}

int cps_readBankData(uint16_t bank_pos, uint16_t pos)
{
    if (bank_pos != 0)
        return -1;

    c62_storage_t *s = c62_storage_get();
    uint16_t seen = 0;
    int found = -1;

    c62_storage_lock();
    for (uint16_t i = 0; i < C62_CH_COUNT; i++)
    {
        if (!s->channel_used[i])
            continue;
        if (seen == pos)
        {
            found = (int)i;
            break;
        }
        seen++;
    }
    c62_storage_unlock();
    return found;
}

int cps_writeContact(contact_t contact, uint16_t pos)
{
    (void)contact;
    (void)pos;
    return -1;
}

int cps_writeChannel(channel_t channel, uint16_t pos)
{
    if (pos >= C62_CH_COUNT)
        return -1;

    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    c62_channel_store(&s->channels[pos], &s->ch_dv[pos], &channel);
    s->channel_used[pos] = 1;
    c62_storage_mark_dirty_held();
    c62_storage_unlock();
    c62_identitySetChannel(pos, channel.identity);
    return 0;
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

    if (pos >= C62_CH_COUNT)
        return -1;

    c62_storage_t *s = c62_storage_get();

    c62_storage_lock();
    s->channel_used[pos] = 0;
    memset(&s->channels[pos], 0, sizeof(s->channels[pos]));
    memset(&s->ch_dv[pos], 0, sizeof(s->ch_dv[pos]));
    c62_storage_mark_dirty_held();
    c62_storage_unlock();
    c62_identitySetChannel(pos, 0);
    return 0;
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
