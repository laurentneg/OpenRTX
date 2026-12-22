/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Contacts storage on the C62: the part of storage_partition the settings
 * do not use. See the storage partition layout in
 * platform/targets/c62/README.md.
 */

#include <zephyr/storage/flash_map.h>
#include "interfaces/contacts_store.h"
#include "c62_chan_area.h"

#define C62_JOURNAL_OFF 0x10000u
#define C62_JOURNAL_SIZE 0x4000u
#define C62_IMAGE_OFF (C62_JOURNAL_OFF + C62_JOURNAL_SIZE)
/* The memory channels take the end of the partition (c62_chan_area.h). */
#define C62_IMAGE_END C62_CHAN_AREA_OFF

static int c62_area(enum contactsArea area, const struct flash_area **fa,
                    uint32_t *base, uint32_t *size)
{
    if (flash_area_open(FIXED_PARTITION_ID(storage_partition), fa) != 0)
        return -1;

    if ((*fa)->fa_size < C62_IMAGE_END) {
        flash_area_close(*fa);
        return -1;
    }

    if (area == CONTACTS_JOURNAL) {
        *base = C62_JOURNAL_OFF;
        *size = C62_JOURNAL_SIZE;
    } else {
        *base = C62_IMAGE_OFF;
        *size = C62_IMAGE_END - C62_IMAGE_OFF;
    }

    return 0;
}

uint32_t contacts_storeSize(enum contactsArea area)
{
    const struct flash_area *fa;
    uint32_t base, size;

    if (c62_area(area, &fa, &base, &size) != 0)
        return 0;

    flash_area_close(fa);
    return size;
}

int contacts_storeRead(enum contactsArea area, uint32_t off, void *buf,
                       size_t len)
{
    const struct flash_area *fa;
    uint32_t base, size;
    int ret;

    if (c62_area(area, &fa, &base, &size) != 0)
        return -1;

    if (off > size || len > size - off)
        ret = -1;
    else
        ret = flash_area_read(fa, base + off, buf, len);

    flash_area_close(fa);
    return ret;
}

int contacts_storeWrite(uint32_t off, const void *buf, size_t len)
{
    const struct flash_area *fa;
    uint32_t base, size;
    int ret;

    if (c62_area(CONTACTS_JOURNAL, &fa, &base, &size) != 0)
        return -1;

    if ((off | len) & 3u || off > size || len > size - off)
        ret = -1;
    else
        ret = flash_area_write(fa, base + off, buf, len);

    flash_area_close(fa);
    return ret;
}

int contacts_storeErase(uint32_t off, size_t len)
{
    const struct flash_area *fa;
    uint32_t base, size;
    int ret;

    if (c62_area(CONTACTS_JOURNAL, &fa, &base, &size) != 0)
        return -1;

    if ((off | len) % CONTACTS_STORE_PAGE || off > size || len > size - off)
        ret = -1;
    else
        ret = flash_area_erase(fa, base + off, len);

    flash_area_close(fa);
    return ret;
}
