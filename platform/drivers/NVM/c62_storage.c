/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "c62_storage.h"
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <zephyr/storage/flash_map.h>
#include "core/crc.h"
#include "core/dv_config.h"
#include "interfaces/delays.h"

/*
 * Two copies live in storage_partition, after the first 16 KiB. That window
 * is the EEPROM area of the firmware that only stored settings and the VFO.
 * An image written at offset 0 covers it; it is moved, then the window is
 * erased back to 0xFF so the old layout is empty again. A write erases only
 * the inactive copy, then checks the read-back. A reset in the middle leaves
 * the other copy readable.
 */
#define C62_FLASH_PAGE 4096u
#define C62_EEEP_WINDOW (16u * 1024u)

typedef struct
{
    uint32_t magic;
    uint32_t sequence;
    uint16_t version;
    uint16_t length;
    uint16_t crc;
    uint16_t reserved;
}
__attribute__((packed)) c62_slot_hdr_t;

static c62_storage_t store;
static c62_storage_t snap;
static bool          store_loaded;
static bool          store_dirty;
static bool          store_hold;
static bool          slot_valid;
static int           active_slot;
static uint32_t      active_seq;
static long long     dirty_tick;   /* last change */
static long long     dirty_since;  /* first change not saved yet */
static pthread_mutex_t store_lock = PTHREAD_MUTEX_INITIALIZER;
/* One save at a time; store_lock is let go during the flash work */
static pthread_mutex_t save_lock = PTHREAD_MUTEX_INITIALIZER;

/*
 * Saved once nothing changed for SAVE_QUIET_MS, or SAVE_LATEST_MS after
 * the first change. Saved one second after each change, a run of Up/Down
 * presses (each changes the VFO) erased the flash every second or two:
 * the radio runs its code from that flash and stalls up to 140 ms, and
 * a key pressed and let go meanwhile was lost (console log 2026-12-31).
 */
#define SAVE_QUIET_MS  3000
#define SAVE_LATEST_MS 15000

_Static_assert(sizeof(c62_storage_t) < 65535u, "storage image too large");
_Static_assert(offsetof(c62_storage_t, dv) == 7232u,
               "v4 image size changed; migration would mis-read");
_Static_assert(sizeof(c62_slot_hdr_t) + sizeof(c62_storage_t) <= 16384u,
               "C62 storage no longer fits the 16 KiB slot");
/* Slot 1 sits one span after slot 0: a longer span would lose it. */
_Static_assert(sizeof(c62_slot_hdr_t) + sizeof(c62_storage_t) <= 12288u,
               "C62 slot span grew; older images in slot 1 would be lost");
/* The channel identity, last, lives in the identity area (identities_c62) */
_Static_assert(sizeof(dvChan_t) ==
               offsetof(channel_t, identity) - offsetof(channel_t, nxdn_ran),
               "dvChan_t does not match the channel tail");
_Static_assert(offsetof(channel_t, identity) + 1 == sizeof(channel_t),
               "channel identity is the last channel field");

static void c62_storage_defaults(void)
{
    memset(&store, 0, sizeof(store));
    store.magic          = C62_STORAGE_MAGIC;
    store.version        = C62_STORAGE_VERSION;
    c62_settings_store(&store, &default_settings);
    {
        channel_t def = cps_getDefaultChannel();

        c62_channel_store(&store.vfo_a, &store.vfo_dv[0], &def);
        c62_channel_store(&store.vfo_b, &store.vfo_dv[1], &def);
    }
    store.channel_index  = 0;
    store.ui_screen      = 0; /* MAIN_VFO */
    store.bank_enabled   = 0;
    store.bank           = 0;
    dv_config_defaults(&store.dv, default_settings.callsign);
    dmr_config_defaults(&store.dmr);
    slot_valid           = false;
    active_slot          = 0;
    active_seq           = 0;
}

static uint16_t c62_crc_len(const c62_storage_t *s, size_t len)
{
    const uint8_t *p = (const uint8_t *)s;
    size_t off = offsetof(c62_storage_t, settings);

    if (len < off)
        return 0;
    return crc_ccitt(p + off, len - off);
}

static uint16_t c62_storage_crc(const c62_storage_t *s)
{
    return c62_crc_len(s, sizeof(c62_storage_t));
}

static size_t c62_slot_span(void)
{
    size_t n = sizeof(c62_slot_hdr_t) + sizeof(c62_storage_t);

    n = (n + 3u) & ~3u;
    n = (n + (C62_FLASH_PAGE - 1u)) & ~(C62_FLASH_PAGE - 1u);
    return n;
}

static off_t c62_slot_off(int slot)
{
    return (off_t)C62_EEEP_WINDOW + (off_t)slot * (off_t)c62_slot_span();
}

static bool c62_hdr_ok(const c62_slot_hdr_t *hdr)
{
    size_t v4 = offsetof(c62_storage_t, dv);

    if (hdr->magic != C62_STORAGE_MAGIC || hdr->sequence == 0)
        return false;
    if (hdr->version == C62_STORAGE_V4 && hdr->length == v4)
        return true;
    if (hdr->version == C62_STORAGE_V5 &&
        hdr->length == offsetof(c62_storage_t, vfo_dv))
        return true;
    if (hdr->version == C62_STORAGE_V6 &&
        hdr->length == offsetof(c62_storage_t, dmr))
        return true;
    if (hdr->version == C62_STORAGE_V7 &&
        hdr->length == offsetof(c62_storage_t, settings_tail))
        return true;
    return hdr->version == C62_STORAGE_VERSION &&
           hdr->length == sizeof(c62_storage_t);
}

static int c62_write_aligned(const struct flash_area *fa, off_t off,
                             const void *data, size_t len)
{
    size_t head = len & ~3u;
    int ret = 0;

    if (head != 0)
        ret = flash_area_write(fa, off, data, head);
    if (ret != 0 || head == len)
        return ret;

    uint8_t tail[4];
    memset(tail, 0xff, sizeof(tail));
    memcpy(tail, (const uint8_t *)data + head, len - head);
    return flash_area_write(fa, off + (off_t)head, tail, sizeof(tail));
}

static bool c62_readback_ok(const struct flash_area *fa, off_t off,
                            const c62_slot_hdr_t *hdr,
                            const c62_storage_t *img)
{
    c62_slot_hdr_t got;
    uint8_t buf[64];
    const uint8_t *src = (const uint8_t *)img;
    size_t left = sizeof(*img);
    off_t pos = off + (off_t)sizeof(*hdr);

    if (flash_area_read(fa, off, &got, sizeof(got)) != 0)
        return false;
    if (got.magic != hdr->magic || got.sequence != hdr->sequence ||
        got.version != hdr->version || got.length != hdr->length ||
        got.crc != hdr->crc)
        return false;

    while (left != 0)
    {
        size_t n = left > sizeof(buf) ? sizeof(buf) : left;

        if (flash_area_read(fa, pos, buf, n) != 0)
            return false;
        if (memcmp(buf, src, n) != 0)
            return false;
        src += n;
        pos += (off_t)n;
        left -= n;
    }
    return true;
}

static bool c62_load_at(const struct flash_area *fa, off_t off,
                        uint32_t *seq, bool *migrated)
{
    c62_slot_hdr_t hdr;

    *migrated = false;
    if (flash_area_read(fa, off, &hdr, sizeof(hdr)) != 0)
        return false;
    if (!c62_hdr_ok(&hdr))
        return false;
    memset(&snap, 0, sizeof(snap));
    if (flash_area_read(fa, off + (off_t)sizeof(hdr),
                        &snap, hdr.length) != 0)
        return false;
    if (hdr.crc != crc_ccitt(&snap, hdr.length))
        return false;
    if (snap.magic != C62_STORAGE_MAGIC ||
        snap.version != hdr.version ||
        snap.crc != c62_crc_len(&snap, hdr.length))
        return false;

    if (hdr.version == C62_STORAGE_V4) {
        settings_t set;

        c62_settings_load(&set, &snap);
        dv_config_defaults(&snap.dv, set.callsign);
        snap.version = C62_STORAGE_VERSION;
        *migrated = true;
    } else if (hdr.version == C62_STORAGE_V5 ||
               hdr.version == C62_STORAGE_V6 ||
               hdr.version == C62_STORAGE_V7) {
        snap.version = C62_STORAGE_VERSION;
        *migrated = true;
    }
    /* Images before v7 have no DMR settings: start from defaults. */
    if (hdr.version < C62_STORAGE_V7)
        dmr_config_defaults(&snap.dmr);
    /* Images before v8 have no settings tail: take it from the defaults. */
    if (hdr.version < C62_STORAGE_VERSION)
    {
        memset(snap.settings_tail.raw, 0, sizeof(snap.settings_tail.raw));
        memcpy(snap.settings_tail.raw,
               (const uint8_t *)&default_settings + C62_SETTINGS_PREFIX,
               C62_SETTINGS_TAIL);
    }

    *seq = hdr.sequence;
    return true;
}

static bool c62_load_slot(const struct flash_area *fa, int slot,
                          uint32_t *seq, bool *migrated)
{
    return c62_load_at(fa, c62_slot_off(slot), seq, migrated);
}

/* True when a storage image was written over the stable EEPROM window. */
static bool c62_window_is_opnx(const struct flash_area *fa)
{
    c62_slot_hdr_t hdr;

    if (flash_area_read(fa, 0, &hdr, sizeof(hdr)) != 0)
        return false;
    return hdr.magic == C62_STORAGE_MAGIC;
}

int c62_storage_load(void)
{
    const struct flash_area *fa = NULL;
    int ret;
    bool any = false;
    bool legacy = false;
    bool best_migrated = false;
    uint32_t best_seq = 0;
    int best_slot = 0;

    pthread_mutex_lock(&store_lock);
    if (store_loaded)
    {
        pthread_mutex_unlock(&store_lock);
        return 0;
    }

    ret = flash_area_open(FIXED_PARTITION_ID(storage_partition), &fa);
    if (ret != 0)
    {
        c62_storage_defaults();
        store_loaded = true;
        store_dirty  = false;
        pthread_mutex_unlock(&store_lock);
        return -1;
    }

    if (C62_EEEP_WINDOW + c62_slot_span() * 2u > fa->fa_size)
    {
        flash_area_close(fa);
        c62_storage_defaults();
        store_loaded = true;
        store_dirty  = false;
        pthread_mutex_unlock(&store_lock);
        return -1;
    }

    for (int slot = 0; slot < 2; slot++)
    {
        uint32_t seq = 0;
        bool migrated = false;

        if (!c62_load_slot(fa, slot, &seq, &migrated))
            continue;
        if (!any || seq > best_seq)
        {
            memcpy(&store, &snap, sizeof(store));
            best_seq      = seq;
            best_slot     = slot;
            best_migrated = migrated;
            any           = true;
        }
    }

    /*
     * Image left at offset 0 by a previous firmware. Keep it if nothing
     * valid sits past the EEPROM window, then erase that window.
     */
    if (!any && c62_load_at(fa, 0, &best_seq, &best_migrated))
    {
        memcpy(&store, &snap, sizeof(store));
        any       = true;
        best_slot = 0;
        legacy    = true;
    }
    if (c62_window_is_opnx(fa))
        flash_area_erase(fa, 0, C62_EEEP_WINDOW);
    flash_area_close(fa);

    if (!any)
    {
        c62_storage_defaults();
        store_loaded = true;
        store_dirty  = false;
        pthread_mutex_unlock(&store_lock);
        return -1;
    }

    slot_valid   = !legacy;
    active_slot  = best_slot;
    active_seq   = best_seq;
    store_loaded = true;
    store_dirty  = legacy || best_migrated;
    pthread_mutex_unlock(&store_lock);
    if (legacy)
        c62_storage_save();
    return 0;
}

int c62_storage_save(void)
{
    const struct flash_area *fa = NULL;
    c62_slot_hdr_t hdr;
    int target;
    int ret;
    off_t off;
    size_t span;
    bool loaded;

    /* Loaded first: a legacy image loaded saves itself (save_lock) */
    pthread_mutex_lock(&store_lock);
    loaded = store_loaded;
    pthread_mutex_unlock(&store_lock);
    if (!loaded)
        c62_storage_load();

    pthread_mutex_lock(&save_lock);
    pthread_mutex_lock(&store_lock);

    if (!store_dirty)
    {
        pthread_mutex_unlock(&store_lock);
        pthread_mutex_unlock(&save_lock);
        return 0;
    }

    store.magic   = C62_STORAGE_MAGIC;
    store.version = C62_STORAGE_VERSION;
    store.crc     = c62_storage_crc(&store);
    memcpy(&snap, &store, sizeof(snap));

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic    = C62_STORAGE_MAGIC;
    hdr.sequence = active_seq + 1u;
    if (hdr.sequence == 0)
        hdr.sequence = 1;
    hdr.version  = C62_STORAGE_VERSION;
    hdr.length   = sizeof(c62_storage_t);
    hdr.crc      = crc_ccitt(&snap, sizeof(snap));
    target       = slot_valid ? (1 - active_slot) : 0;
    span         = c62_slot_span();
    off          = c62_slot_off(target);
    /*
     * The settings stay free during the erase: the state thread, which
     * updates them under the state lock, held the UI loop (and its
     * keyboard reading) for the whole erase.
     */
    pthread_mutex_unlock(&store_lock);

    ret = flash_area_open(FIXED_PARTITION_ID(storage_partition), &fa);
    if (ret != 0)
    {
        pthread_mutex_lock(&store_lock);
        dirty_tick = getTick();
        pthread_mutex_unlock(&store_lock);
        pthread_mutex_unlock(&save_lock);
        return -1;
    }

    if (C62_EEEP_WINDOW + span * 2u > fa->fa_size)
    {
        flash_area_close(fa);
        pthread_mutex_lock(&store_lock);
        dirty_tick = getTick();
        pthread_mutex_unlock(&store_lock);
        pthread_mutex_unlock(&save_lock);
        return -1;
    }

    long long t0 = getTick();

    ret = flash_area_erase(fa, off, span);
    if (ret == 0)
        ret = c62_write_aligned(fa, off, &hdr, sizeof(hdr));
    if (ret == 0)
        ret = c62_write_aligned(fa, off + (off_t)sizeof(hdr),
                                &snap, sizeof(snap));
    if (ret == 0 && !c62_readback_ok(fa, off, &hdr, &snap))
        ret = -1;

    flash_area_close(fa);
    /* Each save holds the settings for its erase: logged, to find the
     * keys lost while it runs */
    printf("storage: saved %u bytes in %lld ms\n", (unsigned) span,
           getTick() - t0);

    pthread_mutex_lock(&store_lock);
    if (ret == 0)
    {
        slot_valid  = true;
        active_slot = target;
        active_seq  = hdr.sequence;
        /* Changed during the save: the change waits for the next one */
        if (memcmp(&store, &snap, sizeof(store)) == 0)
            store_dirty = false;
        else
            dirty_since = getTick();
    }
    else
    {
        dirty_tick = getTick();
    }

    pthread_mutex_unlock(&store_lock);
    pthread_mutex_unlock(&save_lock);
    return ret == 0 ? 0 : -1;
}

void c62_storage_poll(void)
{
    bool due;

    pthread_mutex_lock(&store_lock);
    {
        long long now = getTick();

        due = store_loaded && store_dirty && !store_hold &&
              ((now - dirty_tick) >= SAVE_QUIET_MS ||
               (now - dirty_since) >= SAVE_LATEST_MS);
    }
    pthread_mutex_unlock(&store_lock);

    if (due)
        c62_storage_save();
}

void c62_storage_hold(bool hold)
{
    pthread_mutex_lock(&store_lock);
    store_hold = hold;
    pthread_mutex_unlock(&store_lock);
}

bool c62_storage_held(void)
{
    bool held;

    pthread_mutex_lock(&store_lock);
    held = store_hold;
    pthread_mutex_unlock(&store_lock);
    return held;
}

void c62_storage_lock(void)
{
    pthread_mutex_lock(&store_lock);
}

void c62_storage_unlock(void)
{
    pthread_mutex_unlock(&store_lock);
}

void c62_storage_mark_dirty_held(void)
{
    long long now = getTick();

    if (!store_dirty)
        dirty_since = now;
    dirty_tick = now;
    store_dirty = true;
}

void c62_storage_mark_dirty(void)
{
    c62_storage_lock();
    c62_storage_mark_dirty_held();
    c62_storage_unlock();
}

c62_storage_t *c62_storage_get(void)
{
    if (!store_loaded)
        c62_storage_load();
    return &store;
}
