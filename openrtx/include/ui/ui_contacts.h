/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef UI_CONTACTS_H
#define UI_CONTACTS_H

#ifdef CONFIG_CONTACTS_DB

#include <stdbool.h>
#include <stdint.h>
#include "core/contacts.h"
#include "core/graphics.h"

/*
 * Menu > Contacts on radios with the contacts database: a list searched
 * by callsign, a contact card, and an editor. ui.c handles the keys,
 * ui_contacts.c draws.
 */

/** Rows of the contact editor. */
enum contactEditRow
{
    CED_CALL = 0,
    CED_NAME,
    CED_CITY,
    CED_MODE,
    CED_ID,
    CED_TYPE,
    CED_SAVE,
    CED_ROWS
};

typedef struct
{
    char search[CONTACT_CALL_LEN + 2]; /**< Typed prefix, "_" when empty */
    uint32_t count;                    /**< Contacts matching the search  */
    uint32_t pos;                      /**< Selected row                  */
    uint32_t top;                      /**< First row on screen           */
    dbContact_t cur;                   /**< Card shown, or being edited   */
    dbContact_t orig;                  /**< Contact before the edit       */
    bool is_new;                       /**< Editing a new contact         */
    bool confirm_delete;               /**< Card asks to confirm delete   */
    bool from_main;                    /**< Editor opened from last heard */
    uint8_t row;                       /**< Editor row                    */
    bool typing;                       /**< Editor row being typed        */
    const char *notice;                /**< One-line message, or NULL     */
    long long notice_end;              /**< Tick the message goes away   */
} uiContacts_t;

extern uiContacts_t ui_contacts;

/**
 * @return colour of a contact mode, the same as the caller card's.
 */
color_t ui_contactColour(uint8_t mode);

/**
 * @return contact mode of an OPMODE_*, CONTACT_ANY_MODE for none.
 */
uint8_t ui_contactModeOf(uint8_t opmode);

/** Search the list again and keep the selection on screen. */
void ui_contactsRefresh(void);

/** Show a message on the contacts screens for a few seconds. */
void ui_contactsNotice(const char *text);

void ui_drawContactsList(const char *typing);
void ui_drawContactCard(void);
void ui_drawContactEdit(const char *typing);

#endif /* CONFIG_CONTACTS_DB */

#endif /* UI_CONTACTS_H */
