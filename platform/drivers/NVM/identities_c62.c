/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <pthread.h>
#include <string.h>
#include <zephyr/storage/flash_map.h>
#include "core/crc.h"
#include "core/identity.h"
#include "interfaces/delays.h"
#include "identities_c62.h"

#define ID_AREA_OFF   0xC000u
#define ID_PAGE       0x1000u
#define ID_CHANNELS   64u

typedef struct
{
    char     magic[4];  /* "OID1" */
    uint32_t seq;
    uint16_t length;    /* sizeof(idArea_t) */
    uint16_t crc;       /* CRC-CCITT of the area */
    uint32_t spare;
}
__attribute__((packed)) idHdr_t;

typedef struct
{
    identityTable_t table;
    uint8_t channel[ID_CHANNELS];
    uint8_t vfo[2];
    uint8_t spare[2];
}
__attribute__((packed)) idArea_t;

_Static_assert(sizeof(idHdr_t) == 16, "identity header is 16 bytes");
_Static_assert(sizeof(idArea_t) == 456, "identity area is 456 bytes");
_Static_assert(sizeof(idHdr_t) + sizeof(idArea_t) <= ID_PAGE,
               "identity area fits a page");

static idArea_t area;
static bool loaded;
static bool found;
static bool dirty;
static int active = -1;
static uint32_t seq;
static long long dirty_tick;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static bool readPage(const struct flash_area *fa, int page, idArea_t *out,
                     uint32_t *s)
{
    idHdr_t h;
    off_t off = (off_t)(ID_AREA_OFF + (uint32_t)page * ID_PAGE);

    if (flash_area_read(fa, off, &h, sizeof(h)) != 0)
        return false;
    if (memcmp(h.magic, "OID1", 4) != 0 || h.length != sizeof(*out) ||
        h.seq == 0 || h.seq == 0xFFFFFFFFu)
        return false;
    if (flash_area_read(fa, off + (off_t)sizeof(h), out, sizeof(*out)) != 0)
        return false;
    if (crc_ccitt(out, sizeof(*out)) != h.crc)
        return false;

    *s = h.seq;
    return true;
}

static void load(void)
{
    const struct flash_area *fa;
    idArea_t tmp;
    uint32_t s;

    if (loaded)
        return;
    loaded = true;
    memset(&area, 0, sizeof(area));

    if (flash_area_open(FIXED_PARTITION_ID(storage_partition), &fa) != 0)
        return;
    for (int p = 0; p < 2; p++) {
        if (readPage(fa, p, &tmp, &s) && (!found || s > seq)) {
            area = tmp;
            seq = s;
            active = p;
            found = true;
        }
    }
    flash_area_close(fa);
}

static void markDirty(void)
{
    if (!dirty)
        dirty_tick = getTick();
    dirty = true;
}

/* Body first, header last: a reset halfway keeps the old page live. */
static int save(void)
{
    const struct flash_area *fa;
    idHdr_t h;
    int page = (active == 0) ? 1 : 0;
    off_t off = (off_t)(ID_AREA_OFF + (uint32_t)page * ID_PAGE);
    int ret;

    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "OID1", 4);
    h.seq = seq + 1;
    h.length = sizeof(area);
    h.crc = crc_ccitt(&area, sizeof(area));

    if (flash_area_open(FIXED_PARTITION_ID(storage_partition), &fa) != 0)
        return -1;
    ret = flash_area_erase(fa, off, ID_PAGE);
    if (ret == 0)
        ret = flash_area_write(fa, off + (off_t)sizeof(h), &area,
                               sizeof(area));
    if (ret == 0)
        ret = flash_area_write(fa, off, &h, sizeof(h));
    flash_area_close(fa);

    if (ret == 0) {
        active = page;
        seq = h.seq;
        found = true;
        dirty = false;
    } else {
        dirty_tick = getTick();
    }
    return ret;
}

int nvm_readIdentities(identityTable_t *t)
{
    int ret;

    pthread_mutex_lock(&lock);
    load();
    *t = area.table;
    ret = found ? 0 : -1;
    pthread_mutex_unlock(&lock);
    return ret;
}

int nvm_writeIdentities(const identityTable_t *t)
{
    pthread_mutex_lock(&lock);
    load();
    if (!found || memcmp(&area.table, t, sizeof(*t)) != 0) {
        area.table = *t;
        markDirty();
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

uint8_t c62_identityChannel(uint16_t pos)
{
    uint8_t v = 0;

    pthread_mutex_lock(&lock);
    load();
    if (pos < ID_CHANNELS && area.channel[pos] <= IDENTITY_MAX)
        v = area.channel[pos];
    pthread_mutex_unlock(&lock);
    return v;
}

void c62_identitySetChannel(uint16_t pos, uint8_t identity)
{
    if (pos >= ID_CHANNELS)
        return;
    if (identity > IDENTITY_MAX)
        identity = 0;

    pthread_mutex_lock(&lock);
    load();
    if (area.channel[pos] != identity) {
        area.channel[pos] = identity;
        markDirty();
    }
    pthread_mutex_unlock(&lock);
}

uint8_t c62_identityVfo(uint8_t side)
{
    uint8_t v = 0;

    pthread_mutex_lock(&lock);
    load();
    if (side < 2 && area.vfo[side] <= IDENTITY_MAX)
        v = area.vfo[side];
    pthread_mutex_unlock(&lock);
    return v;
}

void c62_identitySetVfo(uint8_t side, uint8_t identity)
{
    if (side >= 2)
        return;
    if (identity > IDENTITY_MAX)
        identity = 0;

    pthread_mutex_lock(&lock);
    load();
    if (area.vfo[side] != identity) {
        area.vfo[side] = identity;
        markDirty();
    }
    pthread_mutex_unlock(&lock);
}

void c62_identities_poll(void)
{
    pthread_mutex_lock(&lock);
    if (dirty && (getTick() - dirty_tick) >= 1000)
        save();
    pthread_mutex_unlock(&lock);
}

void c62_identities_flush(void)
{
    pthread_mutex_lock(&lock);
    if (dirty)
        save();
    pthread_mutex_unlock(&lock);
}
