/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_STORAGE_H
#define C62_STORAGE_H

#include <stdbool.h>
#include <stdint.h>
#include "core/cps.h"
#include "core/dv_config.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

#define C62_CH_COUNT           64
#define C62_STORAGE_MAGIC      0x584E504Fu  /* "OPNX" */
#define C62_STORAGE_V4         4
#define C62_STORAGE_VERSION    5

/**
 * On-flash / RAM image for C62 settings, VFOs, channels and TETRA data.
 */
typedef struct
{
    uint32_t         magic;
    uint16_t         version;
    uint16_t         crc;
    settings_t       settings;
    channel_t        vfo_a;
    channel_t        vfo_b;
    uint16_t         channel_index;
    uint8_t          ui_screen;
    uint8_t          bank_enabled;
    uint16_t         bank;
    tetraGroup_t     tetra_groups[TETRA_GROUP_MAX];
    tetraGroupList_t tetra_lists[TETRA_LIST_MAX];
    uint8_t          channel_used[C62_CH_COUNT];
    channel_t        channels[C62_CH_COUNT];
    dvConfig_t       dv;
}
__attribute__((packed)) c62_storage_t;

/**
 * Load storage from flash into the RAM cache (idempotent).
 * @return 0 on success / valid cache, -1 if flash invalid (defaults applied).
 */
int c62_storage_load(void);

/**
 * Persist the RAM cache to the inactive flash slot if dirty.
 * The previous slot is left intact until the new one reads back.
 * @return 0 on success, -1 on failure.
 */
int c62_storage_save(void);

/**
 * Write the cache if it has been dirty for at least one second.
 */
void c62_storage_poll(void);

/**
 * Mark the RAM cache dirty (needs flash write).
 * Caller must not hold c62_storage_lock().
 */
void c62_storage_mark_dirty(void);

/**
 * Lock the RAM cache. Hold it across a read or a write of the image.
 */
void c62_storage_lock(void);

/**
 * Unlock the RAM cache.
 */
void c62_storage_unlock(void);

/**
 * Same as c62_storage_mark_dirty(), with the lock already held.
 */
void c62_storage_mark_dirty_held(void);

/**
 * Access the RAM cache. Valid after c62_storage_load().
 */
c62_storage_t *c62_storage_get(void);

#ifdef __cplusplus
}
#endif

#endif /* C62_STORAGE_H */
