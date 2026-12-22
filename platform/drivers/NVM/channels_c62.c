/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "channels_c62.h"
#include <pthread.h>
#include <string.h>
#include <zephyr/storage/flash_map.h>
#include "c62_chan_area.h"
#include "c62_storage.h"
#include "identities_c62.h"
#include "interfaces/delays.h"

/* 78 KB: the internal RAM has not that much to spare, PSRAM has. */
static c62_chanArea_t area __attribute__((section(".psram_section")));
static bool loaded;
static long long dirty_tick;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* Flash writes go through internal RAM, not straight from PSRAM. */
static uint8_t bounce[256] __attribute__((aligned(4)));

static int fl_read(void *ctx, uint32_t off, void *buf, size_t len)
{
    return flash_area_read((const struct flash_area *)ctx,
                           (off_t)(C62_CHAN_AREA_OFF + off), buf, len);
}

static int fl_erase(void *ctx, uint32_t off, size_t len)
{
    return flash_area_erase((const struct flash_area *)ctx,
                            (off_t)(C62_CHAN_AREA_OFF + off), len);
}

static int fl_write(void *ctx, uint32_t off, const void *buf, size_t len)
{
    const uint8_t *src = (const uint8_t *)buf;

    while (len != 0) {
        size_t n = len > sizeof(bounce) ? sizeof(bounce) : len;
        int ret;

        memcpy(bounce, src, n);
        ret = flash_area_write((const struct flash_area *)ctx,
                               (off_t)(C62_CHAN_AREA_OFF + off), bounce, n);
        if (ret != 0)
            return ret;
        off += (uint32_t)n;
        src += n;
        len -= n;
    }
    return 0;
}

static bool legacy(uint16_t pos, channel_t *ch, void *ctx)
{
    c62_storage_t *s = c62_storage_get();
    bool used;

    (void)ctx;
    c62_storage_lock();
    used = s->channel_used[pos] != 0;
    if (used)
        c62_channel_load(ch, &s->channels[pos], &s->ch_dv[pos]);
    c62_storage_unlock();
    if (used)
        ch->identity = c62_identityChannel(pos);
    return used;
}

static bool open_area(const struct flash_area **fa, c62_chanFlash_t *fl)
{
    if (flash_area_open(FIXED_PARTITION_ID(storage_partition), fa) != 0)
        return false;
    if ((*fa)->fa_size < C62_CHAN_AREA_OFF + C62_CHAN_AREA_SIZE) {
        flash_area_close(*fa);
        return false;
    }
    fl->read = fl_read;
    fl->erase = fl_erase;
    fl->write = fl_write;
    fl->ctx = (void *)*fa;
    return true;
}

/* Called with the lock held. */
static void load(void)
{
    const struct flash_area *fa;
    c62_chanFlash_t fl;

    if (loaded)
        return;
    loaded = true;
    c62_storage_load();
    if (!open_area(&fa, &fl)) {
        /* No area: the channels of the old storage, kept in RAM only. */
        memset(&area, 0, sizeof(area));
        for (uint16_t i = 0; i < C62_CHAN_LEGACY; i++) {
            channel_t ch;

            if (legacy(i, &ch, NULL))
                c62_chan_area_set(&area, i, &ch);
        }
        area.dirty = 0;
        return;
    }
    c62_chan_area_load(&area, &fl, legacy, NULL);
    flash_area_close(fa);
    if (area.dirty != 0)
        dirty_tick = getTick();
}

static void changed(uint32_t before)
{
    if (before == 0 && area.dirty != 0)
        dirty_tick = getTick();
}

int c62_channels_read(uint16_t pos, channel_t *ch)
{
    int ret;

    if (ch == NULL)
        return -1;
    pthread_mutex_lock(&lock);
    load();
    ret = c62_chan_area_get(&area, pos, ch);
    pthread_mutex_unlock(&lock);
    return ret;
}

int c62_channels_write(uint16_t pos, const channel_t *ch)
{
    int ret;
    uint32_t before;

    if (ch == NULL)
        return -1;
    pthread_mutex_lock(&lock);
    load();
    before = area.dirty;
    ret = c62_chan_area_set(&area, pos, ch);
    changed(before);
    pthread_mutex_unlock(&lock);
    return ret;
}

int c62_channels_delete(uint16_t pos)
{
    int ret;
    uint32_t before;

    pthread_mutex_lock(&lock);
    load();
    before = area.dirty;
    ret = c62_chan_area_delete(&area, pos);
    changed(before);
    pthread_mutex_unlock(&lock);
    return ret;
}

bool c62_channels_used(uint16_t pos)
{
    bool used;

    pthread_mutex_lock(&lock);
    load();
    used = c62_chan_area_used(&area, pos);
    pthread_mutex_unlock(&lock);
    return used;
}

uint16_t c62_channels_count(void)
{
    uint16_t n;

    pthread_mutex_lock(&lock);
    load();
    n = c62_chan_area_count(&area);
    pthread_mutex_unlock(&lock);
    return n;
}

void c62_channels_clear(void)
{
    uint32_t before;

    pthread_mutex_lock(&lock);
    load();
    before = area.dirty;
    c62_chan_area_clear(&area);
    changed(before);
    pthread_mutex_unlock(&lock);
}

/* Called with the lock held. */
static void save(void)
{
    const struct flash_area *fa;
    c62_chanFlash_t fl;

    if (area.dirty == 0)
        return;
    if (!open_area(&fa, &fl)) {
        area.dirty = 0;
        return;
    }
    if (c62_chan_area_flush(&area, &fl) != 0)
        dirty_tick = getTick();
    flash_area_close(fa);
}

void c62_channels_poll(void)
{
    pthread_mutex_lock(&lock);
    if (loaded && area.dirty != 0 && !c62_storage_held()
        && (getTick() - dirty_tick) >= 1000)
        save();
    pthread_mutex_unlock(&lock);
}

void c62_channels_flush(void)
{
    pthread_mutex_lock(&lock);
    /* While the PC link owns the flash, what it writes wins. */
    if (loaded && !c62_storage_held())
        save();
    pthread_mutex_unlock(&lock);
}
