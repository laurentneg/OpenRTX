/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CONTACTS_H
#define CONTACTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Contacts database shared by all digital modes.
 *
 * The contacts imported from a CSV (scripts/c62_contacts.py) form a
 * read-only image of records sorted by (mode, id), with an index sorted by
 * callsign. The contacts added, edited or deleted on the radio form an
 * overlay kept in RAM and saved as a journal: each change appends one
 * entry, and a full journal bank is compacted into the other bank. At
 * boot the journal is replayed on top of the image.
 *
 * A contact is identified by its mode and id, or by its mode and callsign
 * when its id is 0 (D-STAR, C4FM and M17 have no numeric id).
 *
 * Only the UI thread calls these functions.
 */

enum contactMode
{
    CONTACT_DMR = 0,
    CONTACT_NXDN,
    CONTACT_DPMR,
    CONTACT_YSF,
    CONTACT_DSTAR,
    CONTACT_M17,
    CONTACT_TETRA,
    CONTACT_MODES
};

#define CONTACT_ANY_MODE 0xFF

#define CONTACT_CALL_LEN 8
#define CONTACT_NAME_LEN 16
#define CONTACT_CITY_LEN 12

#define CONTACT_GROUP 0x01 /**< Talkgroup rather than a station. */
#define CONTACT_ALERT 0x02 /**< Call alert requested. */

/** Contacts the radio can add, edit or delete on top of the image. */
#define CONTACTS_OVERLAY_MAX 96

typedef struct
{
    uint32_t id;
    uint8_t mode;
    uint8_t flags;
    char call[CONTACT_CALL_LEN + 1];
    char name[CONTACT_NAME_LEN + 1];
    char city[CONTACT_CITY_LEN + 1];
} dbContact_t;

/**
 * \brief Open the database: check the image and replay the journal.
 *
 * Called by every other function on first use.
 */
void contacts_init(void);

/**
 * \brief Drop what was read and open the database again.
 */
void contacts_reload(void);

/**
 * @return number of contacts in the imported image, 0 when there is none.
 */
uint32_t contacts_imported(void);

/**
 * @return number of contacts added, edited or deleted on the radio.
 */
uint32_t contacts_edited(void);

/**
 * \brief Find a contact by mode and id.
 *
 * @param mode: contact mode, or CONTACT_ANY_MODE.
 * @param id: contact id, not 0.
 * @param c: filled with the contact when found.
 * @return true when found.
 */
bool contacts_findById(uint8_t mode, uint32_t id, dbContact_t *c);

/**
 * \brief Find a contact by its callsign, case ignored.
 *
 * @param mode: preferred mode, or CONTACT_ANY_MODE. A contact of another
 * mode is returned when none of this mode has the callsign.
 * @param call: callsign.
 * @param c: filled with the contact when found.
 * @return true when found.
 */
bool contacts_findByCall(uint8_t mode, const char *call, dbContact_t *c);

/**
 * \brief Select the contacts whose callsign starts with a prefix.
 *
 * The contacts edited on the radio come first, then the imported ones,
 * each in callsign order.
 *
 * @param prefix: callsign prefix, case ignored; "" selects all contacts.
 * @return number of contacts selected.
 */
uint32_t contacts_select(const char *prefix);

/**
 * \brief Read a contact of the current selection.
 *
 * @param pos: position in the selection.
 * @param c: filled with the contact.
 * @return true when pos is in the selection.
 */
bool contacts_selected(uint32_t pos, dbContact_t *c);

/**
 * \brief Add a contact, or replace an existing one.
 *
 * @param c: the contact to save.
 * @param old: the contact being edited, NULL for a new one. When its mode,
 * id or callsign changed, it is deleted.
 * @return 0 on success, -1 when the overlay is full or the flash failed.
 */
int contacts_save(const dbContact_t *c, const dbContact_t *old);

/**
 * \brief Delete a contact.
 *
 * @param c: the contact to delete.
 * @return 0 on success, -1 when the overlay is full or the flash failed.
 */
int contacts_delete(const dbContact_t *c);

/**
 * @param mode: contact mode.
 * @return short mode name ("DMR", "NXDN", "dPMR", "C4FM", "DSTR", "M17",
 * "TETR"), "?" when unknown.
 */
const char *contacts_modeName(uint8_t mode);

#ifdef __cplusplus
}
#endif

#endif /* CONTACTS_H */
