/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_STORAGE_H
#define C62_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "core/cps.h"
#include "core/dv_config.h"
#include "core/settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The unit tests read these headers from C++. */
#if defined(__cplusplus) && !defined(_Static_assert)
#define _Static_assert static_assert
#endif

/*
 * Channel slots of the image: since the channel area (c62_chan_area.h)
 * they are only read once, to fill it, and never written again.
 */
#define C62_CH_COUNT           64
#define C62_STORAGE_MAGIC      0x584E504Fu  /* "OPNX" */
#define C62_STORAGE_V4         4
#define C62_STORAGE_V5         5
#define C62_STORAGE_V6         6
#define C62_STORAGE_V7         7
#define C62_STORAGE_VERSION    8

/*
 * Bytes of channel_t that already existed when dv was appended.
 * Newer per-channel digital fields start at nxdn_ran and are stored
 * after dv, so a v4 image still lines up.
 */
#define C62_CHAN_PREFIX (offsetof(channel_t, nxdn_ran))

typedef struct
{
    uint8_t raw[C62_CHAN_PREFIX];
}
__attribute__((packed)) c62_channel_prefix_t;

/*
 * Bytes of settings_t stored in place, as in v7 and before. Fields added
 * to settings_t later start at spectrum_bins and are stored at the end
 * of the image, so older images keep their layout.
 *
 * The tail area has a fixed size: a field appended to settings_t takes
 * spare bytes without changing the image. Spare bytes are stored as 0,
 * so a new field must use 0 as its default, or be sanitised at boot.
 */
#define C62_SETTINGS_PREFIX     (offsetof(settings_t, spectrum_bins))
#define C62_SETTINGS_TAIL       (sizeof(settings_t) - C62_SETTINGS_PREFIX)
#define C62_SETTINGS_TAIL_SPACE 32u

typedef struct
{
    uint8_t raw[C62_SETTINGS_PREFIX];
}
__attribute__((packed)) c62_settings_prefix_t;

typedef struct
{
    uint8_t raw[C62_SETTINGS_TAIL_SPACE];
}
__attribute__((packed)) c62_settings_tail_t;

_Static_assert(C62_SETTINGS_TAIL <= C62_SETTINGS_TAIL_SPACE,
               "settings_t outgrew the C62 settings tail");

/**
 * On-flash / RAM image for C62 settings, VFOs, channels and TETRA data.
 */
typedef struct
{
    uint32_t         magic;
    uint16_t         version;
    uint16_t         crc;
    c62_settings_prefix_t settings;
    c62_channel_prefix_t vfo_a;
    c62_channel_prefix_t vfo_b;
    uint16_t         channel_index;
    uint8_t          ui_screen;
    uint8_t          bank_enabled;
    uint16_t         bank;
    tetraGroup_t     tetra_groups[TETRA_GROUP_MAX];
    tetraGroupList_t tetra_lists[TETRA_LIST_MAX];
    uint8_t          channel_used[C62_CH_COUNT];
    c62_channel_prefix_t channels[C62_CH_COUNT];
    dvConfig_t       dv;
    dvChan_t         vfo_dv[2];
    dvChan_t         ch_dv[C62_CH_COUNT];
    dmrConfig_t      dmr;           /* v7 */
    c62_settings_tail_t settings_tail; /* v8 */
}
__attribute__((packed)) c62_storage_t;

static inline void c62_settings_load(settings_t *dst,
                                     const c62_storage_t *s)
{
    memcpy(dst, s->settings.raw, C62_SETTINGS_PREFIX);
    memcpy((uint8_t *)dst + C62_SETTINGS_PREFIX, s->settings_tail.raw,
           C62_SETTINGS_TAIL);
}

static inline void c62_settings_store(c62_storage_t *s,
                                      const settings_t *src)
{
    memcpy(s->settings.raw, src, C62_SETTINGS_PREFIX);
    memset(s->settings_tail.raw, 0, sizeof(s->settings_tail.raw));
    memcpy(s->settings_tail.raw, (const uint8_t *)src + C62_SETTINGS_PREFIX,
           C62_SETTINGS_TAIL);
}

/* True when the stored settings differ from src. */
static inline bool c62_settings_differ(const c62_storage_t *s,
                                       const settings_t *src)
{
    return memcmp(s->settings.raw, src, C62_SETTINGS_PREFIX) != 0 ||
           memcmp(s->settings_tail.raw,
                  (const uint8_t *)src + C62_SETTINGS_PREFIX,
                  C62_SETTINGS_TAIL) != 0;
}

static inline void c62_channel_load(channel_t *dst,
                                    const c62_channel_prefix_t *prefix,
                                    const dvChan_t *dv)
{
    memset(dst, 0, sizeof(*dst));
    memcpy(dst, prefix->raw, sizeof(prefix->raw));
    memcpy(&dst->nxdn_ran, dv, sizeof(*dv));
    /* Text fields as the editor will show them (no NUL, no junk). */
    dv_text_clean(dst->ysf_dest, sizeof(dst->ysf_dest));
    dv_text_clean(dst->dstar_ur, sizeof(dst->dstar_ur));
    dv_text_clean(dst->dstar_rpt1, sizeof(dst->dstar_rpt1));
    dv_text_clean(dst->dstar_rpt2, sizeof(dst->dstar_rpt2));
}

static inline void c62_channel_store(c62_channel_prefix_t *prefix,
                                     dvChan_t *dv,
                                     const channel_t *src)
{
    memcpy(prefix->raw, src, sizeof(prefix->raw));
    memcpy(dv, &src->nxdn_ran, sizeof(*dv));
}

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
 * While held, c62_storage_poll() does not write flash (PC-link owns it).
 */
void c62_storage_hold(bool hold);

/** True while the PC link holds the flash (c62_storage_hold()). */
bool c62_storage_held(void);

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
