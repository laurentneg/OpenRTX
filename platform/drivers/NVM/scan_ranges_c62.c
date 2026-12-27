/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * Scan lists of the C62: two 4 KiB pages at 0xE000 of the storage
 * partition, the higher sequence wins, written body first and header
 * last as the identity area. The VFO scan ranges, then the banks and
 * the skipped channels. The area may grow at its end: a shorter area is
 * read as far as it goes and the rest left empty.
 */

#include <pthread.h>
#include <string.h>
#include <zephyr/storage/flash_map.h>
#include "core/crc.h"
#include "core/scan_ranges.h"
#include "core/scan_banks.h"
#include "interfaces/delays.h"
#include "scan_area_c62.h"
#include "scan_ranges_c62.h"

#define SL_AREA_OFF 0xE000u
#define SL_PAGE     0x1000u

typedef struct
{
    char     magic[4];  /* "OSL1" */
    uint32_t seq;
    uint16_t length;    /* bytes of the area that follow */
    uint16_t crc;       /* CRC-CCITT of those bytes */
    uint32_t spare;
}
__attribute__((packed)) slHdr_t;

_Static_assert(sizeof(slHdr_t) == 16, "scan lists header is 16 bytes");
_Static_assert(sizeof(slHdr_t) + sizeof(slArea_t) <= SL_PAGE,
               "scan lists fit a page");

static slArea_t area;
static slArea_t tmp;
static bool loaded;
static bool found;
static bool dirty;
static int active = -1;
static uint32_t seq;
static long long dirty_tick;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static bool readPage(const struct flash_area *fa, int page, slArea_t *out,
                     uint32_t *s)
{
    slHdr_t h;
    off_t off = (off_t)(SL_AREA_OFF + (uint32_t)page * SL_PAGE);

    if (flash_area_read(fa, off, &h, sizeof(h)) != 0)
        return false;
    if (memcmp(h.magic, "OSL1", 4) != 0 || h.seq == 0 ||
        h.seq == 0xFFFFFFFFu || h.length < sizeof(scanRangeTable_t) ||
        h.length > sizeof(*out))
        return false;
    memset(out, 0, sizeof(*out));
    if (flash_area_read(fa, off + (off_t)sizeof(h), out, h.length) != 0)
        return false;
    if (crc_ccitt(out, h.length) != h.crc)
        return false;

    *s = h.seq;
    return true;
}

static void load(void)
{
    const struct flash_area *fa;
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

static int save(void)
{
    const struct flash_area *fa;
    slHdr_t h;
    int page = (active == 0) ? 1 : 0;
    off_t off = (off_t)(SL_AREA_OFF + (uint32_t)page * SL_PAGE);
    int ret;

    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "OSL1", 4);
    h.seq = seq + 1;
    h.length = sl_length(&area);
    h.crc = crc_ccitt(&area, h.length);

    if (flash_area_open(FIXED_PARTITION_ID(storage_partition), &fa) != 0)
        return -1;
    ret = flash_area_erase(fa, off, SL_PAGE);
    if (ret == 0)
        ret = flash_area_write(fa, off + (off_t)sizeof(h), &area,
                               h.length);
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

int nvm_readScanRanges(scanRangeTable_t *t)
{
    int ret;

    pthread_mutex_lock(&lock);
    load();
    *t = area.ranges;
    ret = (found && (area.ranges.flags & SCAN_RANGES_VALID)) ? 0 : -1;
    pthread_mutex_unlock(&lock);
    return ret;
}

static void changed(void)
{
    if (!dirty)
        dirty_tick = getTick();
    dirty = true;
}

int nvm_writeScanRanges(const scanRangeTable_t *t)
{
    pthread_mutex_lock(&lock);
    load();
    if (!found || memcmp(&area.ranges, t, sizeof(*t)) != 0) {
        area.ranges = *t;
        changed();
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

int nvm_readScanBanks(scanBankTable_t *t)
{
    int ret;

    pthread_mutex_lock(&lock);
    load();
    sl_banks_to_ram(&area, t);
    ret = (found && (area.banks.flags & SCAN_BANKS_VALID)) ? 0 : -1;
    pthread_mutex_unlock(&lock);
    return ret;
}

int nvm_writeScanBanks(const scanBankTable_t *t)
{
    pthread_mutex_lock(&lock);
    load();
    sl_banks_to_flash(t, &tmp);
    if (!found || memcmp(&area.banks, &tmp.banks, sizeof(tmp.banks)) != 0 ||
        memcmp(&area.more, &tmp.more, sizeof(tmp.more)) != 0 ||
        memcmp(&area.more2, &tmp.more2, sizeof(tmp.more2)) != 0) {
        area.banks = tmp.banks;
        area.more = tmp.more;
        memcpy(area.more2, tmp.more2, sizeof(area.more2));
        changed();
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

void c62_scan_ranges_poll(void)
{
    pthread_mutex_lock(&lock);
    if (dirty && (getTick() - dirty_tick) >= 1000)
        save();
    pthread_mutex_unlock(&lock);
}

void c62_scan_ranges_flush(void)
{
    pthread_mutex_lock(&lock);
    if (dirty)
        save();
    pthread_mutex_unlock(&lock);
}
