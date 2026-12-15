/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_BANKS_H
#define UI_BANKS_H

#include <stdbool.h>
#include <stdint.h>
#include "core/scan_banks.h"

/** Rows of the bank card. */
enum bankEditRow
{
    BKE_LABEL = 0,
    BKE_CHANNELS,
    BKE_ROAM,           /**< Roaming: Off, or the check interval    */
    BKE_WEAK,           /**< Weak signal that starts a check        */
    BKE_SAVE,
    BKE_ROWS
};

typedef struct
{
    uint8_t    slot;            /**< Slot being edited                    */
    scanBank_t cur;             /**< Bank being edited                    */
    bool       is_new;          /**< Editing a new bank                   */
    bool       confirm_delete;  /**< Menu > Banks asks to confirm         */
    uint8_t    row;             /**< Card row                             */
    bool       typing;          /**< Label being typed                    */
    uint8_t    chk_pos;         /**< Cursor of a checkbox list            */
    uint8_t    chk_n;           /**< Rows of the channel checkbox list    */
    uint8_t    chk_ch[SCAN_BANK_CHANNELS]; /**< Channel of each row       */
    uint16_t   ce_mask;         /**< Channel editor: its banks (bit/slot) */
    uint8_t    ce_row;          /**< Channel editor row to go back to     */
    bool       ce_skip;         /**< Channel editor: Skip scan            */
    const char *notice;         /**< One-line message, or NULL            */
    long long  notice_end;      /**< Tick the message goes away           */
} uiBanks_t;

extern uiBanks_t ui_bnk;

void ui_banksNotice(const char *text);

/** Hint, delete confirmation and notice over Menu > Banks (row selected). */
void ui_drawBanksOverlay(uint8_t selected);

/** @param typing: label being typed, or NULL. */
void ui_drawBankEdit(const char *typing);

/** Channels of the bank being edited, with a box each. */
void ui_drawBankChannels(void);

/** Banks of the channel being edited, with a box each. */
void ui_drawChannelBanks(void);

/** "Relais, Locaux" or "None": the banks of a mask, for the editor. */
void ui_bankMaskText(uint16_t mask, char *buf, uint8_t len);

#endif /* UI_BANKS_H */
