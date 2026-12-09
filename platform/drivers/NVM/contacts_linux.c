/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Contacts storage in the emulator: contacts.bin (an image built by
 * scripts/c62_contacts.py, or one written at 0x2C0000 with its journal in
 * front) and contacts_journal.bin, in $XDG_STATE_HOME/OpenRTX/ or
 * ~/.local/state/OpenRTX/. The journal file is created when missing.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "interfaces/contacts_store.h"

#define LINUX_JOURNAL_SIZE 0x4000u
#define LINUX_IMAGE_MAX 0x8C000u

static char image_path[512];
static char journal_path[512];
static long image_skip = -1;

static void linux_paths(void)
{
    const char *state = getenv("XDG_STATE_HOME");
    const char *home = getenv("HOME");
    char dir[400];

    if (image_skip >= 0)
        return;

    if (state != NULL)
        snprintf(dir, sizeof(dir), "%s/OpenRTX", state);
    else
        snprintf(dir, sizeof(dir), "%s/.local/state/OpenRTX",
                 home ? home : ".");

    snprintf(image_path, sizeof(image_path), "%s/contacts.bin", dir);
    snprintf(journal_path, sizeof(journal_path), "%s/contacts_journal.bin",
             dir);

    // A file built without --keep-journal starts with 16 KiB of journal.
    image_skip = 0;
    FILE *f = fopen(image_path, "rb");
    if (f == NULL)
        return;

    char magic[4];
    if (fread(magic, 1, 4, f) == 4 && memcmp(magic, "OCDB", 4) != 0 &&
        fseek(f, LINUX_JOURNAL_SIZE, SEEK_SET) == 0 &&
        fread(magic, 1, 4, f) == 4 && memcmp(magic, "OCDB", 4) == 0)
        image_skip = LINUX_JOURNAL_SIZE;
    fclose(f);

    f = fopen(journal_path, "rb");
    if (f != NULL) {
        fclose(f);
        return;
    }

    f = fopen(journal_path, "wb");
    if (f == NULL)
        return;
    for (unsigned i = 0; i < LINUX_JOURNAL_SIZE; i++)
        fputc(0xFF, f);
    fclose(f);
}

uint32_t contacts_storeSize(enum contactsArea area)
{
    linux_paths();
    return area == CONTACTS_JOURNAL ? LINUX_JOURNAL_SIZE : LINUX_IMAGE_MAX;
}

int contacts_storeRead(enum contactsArea area, uint32_t off, void *buf,
                       size_t len)
{
    linux_paths();

    uint32_t size = contacts_storeSize(area);
    if (off > size || len > size - off)
        return -1;

    long skip = (area == CONTACTS_IMAGE) ? image_skip : 0;
    FILE *f = fopen(area == CONTACTS_IMAGE ? image_path : journal_path,
                    "rb");

    // Past the end of the file reads as erased flash.
    memset(buf, 0xFF, len);
    if (f == NULL)
        return 0;

    if (fseek(f, skip + (long)off, SEEK_SET) == 0)
        (void)fread(buf, 1, len, f);
    fclose(f);
    return 0;
}

int contacts_storeWrite(uint32_t off, const void *buf, size_t len)
{
    linux_paths();

    if ((off | len) & 3u || off > LINUX_JOURNAL_SIZE ||
        len > LINUX_JOURNAL_SIZE - off)
        return -1;

    FILE *f = fopen(journal_path, "r+b");
    if (f == NULL)
        return -1;

    int ret = -1;
    if (fseek(f, (long)off, SEEK_SET) == 0 && fwrite(buf, 1, len, f) == len)
        ret = 0;
    fclose(f);
    return ret;
}

int contacts_storeErase(uint32_t off, size_t len)
{
    linux_paths();

    if ((off | len) % CONTACTS_STORE_PAGE || off > LINUX_JOURNAL_SIZE ||
        len > LINUX_JOURNAL_SIZE - off)
        return -1;

    FILE *f = fopen(journal_path, "r+b");
    if (f == NULL)
        return -1;

    int ret = 0;
    if (fseek(f, (long)off, SEEK_SET) != 0)
        ret = -1;
    for (size_t i = 0; ret == 0 && i < len; i++)
        if (fputc(0xFF, f) == EOF)
            ret = -1;
    fclose(f);
    return ret;
}
