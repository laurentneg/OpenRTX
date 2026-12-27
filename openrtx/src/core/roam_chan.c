/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/roam_chan.h"
#include <stddef.h>
#include "core/scan_banks.h"
#include "rtx/rtx.h"

bool roam_chan_mode(uint8_t mode)
{
    return mode == OPMODE_TETRA;
}

bool roam_chan_is(const channel_t *ch)
{
    return roam_chan_slot(ch) < SCAN_BANK_MAX;
}

uint8_t roam_chan_slot(const channel_t *ch)
{
    if (ch == NULL || ch->groupList_index != ROAM_CHAN_MARK ||
        ch->scanList_index == 0 || ch->scanList_index > SCAN_BANK_MAX ||
        !roam_chan_mode(ch->mode))
        return SCAN_BANK_MAX;
    return (uint8_t)(ch->scanList_index - 1);
}

void roam_chan_set(channel_t *ch, uint8_t slot)
{
    bool on = slot < SCAN_BANK_MAX;

    ch->scanList_index = on ? (uint8_t)(slot + 1) : 0;
    ch->groupList_index = on ? ROAM_CHAN_MARK : 0;
}

bool roam_chan_site(const channel_t *ch, const channel_t *site)
{
    return site->mode == ch->mode && !roam_chan_is(site);
}

void roam_chan_take(channel_t *ch, const channel_t *site)
{
    ch->rx_frequency = site->rx_frequency;
    ch->tx_frequency = site->tx_frequency;
    ch->bandwidth = site->bandwidth;
}
