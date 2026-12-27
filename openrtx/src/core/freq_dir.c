/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/freq_dir.h"

typedef struct
{
    freqDir_t dir;
    freq_t    rx;
    freq_t    tx;
    int       mem;
}
side_t;

static side_t sides[2];

static bool same(const side_t *s, const channel_t *ch, int mem)
{
    return s->rx == ch->rx_frequency && s->tx == ch->tx_frequency &&
           s->mem == mem;
}

bool freq_dir_set(bool side_b, freqDir_t dir, const channel_t *ch, int mem)
{
    side_t *s = &sides[side_b ? 1 : 0];

    s->dir = FREQ_DIR_NORMAL;
    if (ch->rx_frequency == ch->tx_frequency)
        return false;
    s->dir = dir;
    s->rx = ch->rx_frequency;
    s->tx = ch->tx_frequency;
    s->mem = mem;
    return true;
}

freqDir_t freq_dir_get(bool side_b)
{
    return sides[side_b ? 1 : 0].dir;
}

bool freq_dir_track(bool side_b, const channel_t *ch, int mem)
{
    side_t *s = &sides[side_b ? 1 : 0];

    if (s->dir == FREQ_DIR_NORMAL || same(s, ch, mem))
        return false;
    s->dir = FREQ_DIR_NORMAL;
    return true;
}

void freq_dir_apply(bool side_b, channel_t *ch, int mem)
{
    const side_t *s = &sides[side_b ? 1 : 0];

    if (s->dir == FREQ_DIR_NORMAL || !same(s, ch, mem))
        return;
    if (s->dir == FREQ_DIR_MONO)
    {
        ch->tx_frequency = ch->rx_frequency;
        return;
    }
    ch->rx_frequency = s->tx;
    ch->tx_frequency = s->rx;
    if (ch->mode == OPMODE_FM)
    {
        fmInfo_t fm = ch->fm;

        ch->fm.rxToneEn = fm.txToneEn;
        ch->fm.rxTone = fm.txTone;
        ch->fm.txToneEn = fm.rxToneEn;
        ch->fm.txTone = fm.rxTone;
    }
}
