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

/*
 * Memory channel slots: the C62 has MEM_CHANNELS fixed slots, used or
 * not; elsewhere the codeplug ends at the first gap.
 */
#if defined(PLATFORM_C62) || defined(EMULATOR_C62)
#define MEM_CHANNELS       512
#define MEM_CHANNELS_FIXED 1
#else
#define MEM_CHANNELS       1024
#define MEM_CHANNELS_FIXED 0
#endif

/** Most memory channels a list holds (every channel of the C62). */
#define MEM_LIST_MAX 512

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
 * Bank header, as cps_readBankHeader(). On the C62 the banks are the
 * ones made on the radio (state.scan_banks), else the codeplug's.
 *
 * @param hdr: receives the name and the number of channels.
 * @param pos: bank, 0-based.
 * @return 0, or -1 when there is no such bank.
 */
int mem_bankHeader(bankHdr_t *hdr, uint16_t pos);

/**
 * Channel of a bank, as cps_readBankData().
 *
 * @param bank: bank, 0-based.
 * @param pos: position in the bank, 0-based.
 * @return the channel number, or -1.
 */
int mem_bankChannel(uint16_t bank, uint16_t pos);

/**
 * True when channel pos holds a channel. The default reads the channel;
 * a codeplug driver with a quicker way provides its own.
 */
bool cps_channelExists(uint16_t pos);

/**
 * Fill a list. Channels marked "Skip scan" are left out.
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
 * Fill a list with every memory channel, banks and "Skip scan" ignored:
 * the spectrum names the frequencies that are memory channels.
 *
 * @param list: list to fill.
 * @return number of channels listed.
 */
uint16_t mem_list_all(memList_t *list);

/**
 * @param bank_enabled: false for all the channels.
 * @param bank: bank, 0-based.
 * @param ch: channel number.
 * @return true when the channel is in the bank (always with all channels).
 */
bool mem_bankHas(bool bank_enabled, uint16_t bank, uint16_t ch);

/**
 * Where a channel is in a selection.
 *
 * @param bank_enabled: false for all the channels.
 * @param bank: bank, 0-based.
 * @param ch: channel number.
 * @return its rank in the bank, its number with all channels, -1 when it
 * is not in the bank.
 */
int mem_bankIndex(bool bank_enabled, uint16_t bank, uint16_t ch);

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
