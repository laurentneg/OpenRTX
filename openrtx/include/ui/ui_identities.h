/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_IDENTITIES_H
#define UI_IDENTITIES_H

#ifdef CONFIG_IDENTITIES

#include <stdbool.h>
#include <stdint.h>
#include "core/identity.h"

/** Rows of the identity card, one field per line. */
enum identityEditRow
{
    IDE_LABEL = 0,
    IDE_CALL,
    IDE_SFX,
    IDE_DMR,
    IDE_NXDN,
    IDE_DPMR,
    IDE_ISSI,
    IDE_SAVE,
    IDE_ROWS
};

typedef struct
{
    uint8_t pos;            /**< Selected identity (slot index)     */
    uint8_t slot;           /**< Slot being edited                  */
    identity_t cur;         /**< Identity being edited              */
    bool is_new;            /**< Editing a new identity             */
    bool confirm_delete;    /**< List asks to confirm the delete    */
    uint8_t row;            /**< Card row                           */
    bool typing;            /**< Card row being typed               */
    const char *notice;     /**< One-line message, or NULL          */
    char notice_buf[32];    /**< Text of a composed message         */
    long long notice_end;   /**< Tick the message goes away         */
} uiIdentities_t;

extern uiIdentities_t ui_ids;

/** Slot of the n-th used identity, or IDENTITY_MAX. */
uint8_t ui_identitySlotAt(const identityTable_t *t, uint8_t n);

/** Position in the list of a used slot. */
uint8_t ui_identityRowOf(const identityTable_t *t, uint8_t slot);

void ui_identitiesNotice(const char *text);

void ui_drawIdentitiesList(void);
void ui_drawIdentityEdit(const char *typing);

#endif /* CONFIG_IDENTITIES */

#endif /* UI_IDENTITIES_H */
