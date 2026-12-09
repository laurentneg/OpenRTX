/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef CONTACTS_STORE_H
#define CONTACTS_STORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Storage of the contacts database, implemented by each platform that
 * defines CONFIG_CONTACTS_DB. The image area is only read; the journal
 * area is read, written in 4-byte aligned blocks and erased in
 * CONTACTS_STORE_PAGE pages, like NOR flash.
 */

enum contactsArea
{
    CONTACTS_IMAGE = 0,
    CONTACTS_JOURNAL
};

#define CONTACTS_STORE_PAGE 4096u

/**
 * @param area: storage area.
 * @return area size in bytes, 0 when the area is not there.
 */
uint32_t contacts_storeSize(enum contactsArea area);

/**
 * @return 0 on success, a negative value on error.
 */
int contacts_storeRead(enum contactsArea area, uint32_t off, void *buf,
                       size_t len);

/**
 * \brief Write the journal area; off and len are multiples of 4.
 *
 * @return 0 on success, a negative value on error.
 */
int contacts_storeWrite(uint32_t off, const void *buf, size_t len);

/**
 * \brief Erase the journal area back to 0xFF; off and len are multiples of
 * CONTACTS_STORE_PAGE.
 *
 * @return 0 on success, a negative value on error.
 */
int contacts_storeErase(uint32_t off, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* CONTACTS_STORE_H */
