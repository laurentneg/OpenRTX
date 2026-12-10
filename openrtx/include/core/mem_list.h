/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MEM_LIST_H
#define MEM_LIST_H

#include "core/cps.h"
#include "core/datatypes.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Most memory channels a list holds (the C62 has 64). */
#define MEM_LIST_MAX 160

/**
 * The memory channels the spectrum or the scan go through: the valid
 * channels of a bank, or of the whole codeplug, in order. sel[] is the
 * index the UI loads the channel with (bank position or channel number).
 * Only one user at a time: the spectrum and the scan share mem_list.
 */
typedef struct
{
    uint16_t count;
    bool     bank_enabled;
    uint16_t bank;
    uint16_t sel[MEM_LIST_MAX];
    freq_t   freq[MEM_LIST_MAX];
    uint8_t  mode[MEM_LIST_MAX];    /**< operating mode of each channel */
}
memList_t;

extern memList_t mem_list;

/**
 * Fill a list.
 *
 * @param list: list to fill.
 * @param bank_enabled: true to take the channels of one bank.
 * @param bank: bank number, when bank_enabled.
 * @param current: selection index of the current channel.
 * @param pos: receives the position of the current channel, else 0.
 * @param keep: returns true for a channel to list, may be NULL.
 * @return number of channels listed.
 */
uint16_t mem_list_build(memList_t *list, bool bank_enabled, uint16_t bank,
                        uint16_t current, uint16_t *pos,
                        bool (*keep)(const channel_t *ch));

/**
 * Read the channel at a list position.
 *
 * @param list: the list.
 * @param pos: position, below list->count.
 * @param ch: receives the channel.
 * @return 0 on success, -1 on error.
 */
int mem_list_read(const memList_t *list, uint16_t pos, channel_t *ch);

#ifdef __cplusplus
}
#endif

#endif /* MEM_LIST_H */
