/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/chan_dst.h"
#include <stddef.h>
#include "rtx/rtx.h"

_Static_assert(sizeof(chModeDst_t) <= CPS_STR_SIZE,
               "mode_dst must fit in the channel description");

#define ID24_MAX 0xFFFFFFu
#define P25_MAX  0xFFFFu

bool chan_dst_hasSlot(uint8_t mode)
{
    return mode == OPMODE_DMR || mode == OPMODE_P25 || mode == OPMODE_DPMR;
}

/*
 * The fields are packed: read and written by name, never through a
 * pointer (an unaligned pointer can fault on the Cortex-M).
 */
static uint32_t slotGet(const channel_t *ch, uint8_t mode)
{
    switch (mode)
    {
        case OPMODE_DMR:
            return ch->mode_dst.dmr;
        case OPMODE_P25:
            return ch->mode_dst.p25;
        case OPMODE_DPMR:
            return ch->mode_dst.dpmr;
        default:
            return 0;
    }
}

static void slotSet(channel_t *ch, uint8_t mode, uint32_t v)
{
    switch (mode)
    {
        case OPMODE_DMR:
            ch->mode_dst.dmr = v;
            break;
        case OPMODE_P25:
            ch->mode_dst.p25 = v;
            break;
        case OPMODE_DPMR:
            ch->mode_dst.dpmr = v;
            break;
        default:
            break;
    }
}

/* A value the mode can send: 24 bits, or a P25 talkgroup 1..65535 */
static uint32_t fit(uint8_t mode, uint32_t v)
{
    if (mode == OPMODE_P25)
        return (v == 0 || v > P25_MAX) ? CHAN_DST_DEFAULT : v;
    return v & ID24_MAX;
}

void chan_dst_prepare(channel_t *ch)
{
    static const uint8_t modes[] = { OPMODE_DMR, OPMODE_P25, OPMODE_DPMR };
    bool own;

    if (ch == NULL || ch->mode_dst.magic == CHAN_DST_MAGIC)
        return;
    own = chan_dst_hasSlot(ch->mode);
    for (size_t i = 0; i < sizeof(modes); i++)
    {
        uint8_t m = modes[i];
        bool take = !own || m == ch->mode;

        slotSet(ch, m, take ? fit(m, ch->dpmr_called) : CHAN_DST_DEFAULT);
    }
    ch->mode_dst.holder = ch->mode;
    ch->mode_dst._spare[0] = 0;
    ch->mode_dst._spare[1] = 0;
    ch->mode_dst.tetra = 0;
    ch->mode_dst.magic = CHAN_DST_MAGIC;
}

void chan_dst_follow(channel_t *ch)
{
    if (ch == NULL)
        return;
    /* Not set up before the change: the old mode is not known any more */
    if (ch->mode_dst.magic != CHAN_DST_MAGIC)
        chan_dst_prepare(ch);
    if (ch->mode == ch->mode_dst.holder)
        return;
    /* dpmr_called still holds the value of the mode left, if it has one */
    slotSet(ch, ch->mode_dst.holder, ch->dpmr_called);
    if (chan_dst_hasSlot(ch->mode))
        ch->dpmr_called = slotGet(ch, ch->mode);
    ch->mode_dst.holder = ch->mode;
}

void chan_dst_setMode(channel_t *ch, uint8_t mode)
{
    if (ch == NULL)
        return;
    chan_dst_prepare(ch);
    ch->mode = mode;
    chan_dst_follow(ch);
}

uint32_t chan_dst_get(const channel_t *ch, uint8_t mode)
{
    channel_t c;

    if (ch == NULL)
        return 0;
    if (mode == ch->mode || !chan_dst_hasSlot(mode))
        return ch->dpmr_called;
    c = *ch;
    chan_dst_prepare(&c);
    /* dpmr_called still holds the value of the mode it was set in */
    if (mode == c.mode_dst.holder)
        return c.dpmr_called;
    return slotGet(&c, mode);
}

uint32_t chan_dst_tetraGssi(const channel_t *ch)
{
    if (ch == NULL || ch->mode_dst.magic != CHAN_DST_MAGIC ||
        ch->mode_dst.tetra > ID24_MAX)
        return 0;
    return ch->mode_dst.tetra;
}

void chan_dst_setTetraGssi(channel_t *ch, uint32_t gssi)
{
    if (ch == NULL)
        return;
    chan_dst_prepare(ch);
    ch->mode_dst.tetra = gssi & ID24_MAX;
}
