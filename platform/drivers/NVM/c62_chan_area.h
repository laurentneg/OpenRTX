/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef C62_CHAN_AREA_H
#define C62_CHAN_AREA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "c62_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Memory channels of the C62, in their own area of the storage partition.
 *
 * The channels are kept in groups of C62_CHAN_PER_PAGE, one 4 KiB flash
 * page per group, and each group has two pages: a write erases the page
 * the group is not using, writes the body, then the header, and checks
 * it back. A reset in the middle leaves the other page readable, so a
 * change of one channel rewrites one page, not the whole codeplug.
 *
 * Page: header (16 bytes), then the used bits of the group (4 bytes),
 * then the records. A record is the channel as the settings image of
 * version 8 stores it (prefix, then the digital fields), then its
 * identity.
 *
 * The first 64 channels used to live in the settings image (and their
 * identity in the identity area). While group 0 has no valid page, the
 * area is taken as never written: it is filled from there, and every
 * group is written, group 0 last. That old copy is never changed.
 */

#define C62_CHAN_MAX 512u
#define C62_CHAN_LEGACY C62_CH_COUNT /* channels of the v8 image */
#define C62_CHAN_PER_PAGE 26u
#define C62_CHAN_GROUPS \
    ((C62_CHAN_MAX + C62_CHAN_PER_PAGE - 1u) / C62_CHAN_PER_PAGE)
#define C62_CHAN_PAGE 0x1000u
#define C62_CHAN_AREA_SIZE (C62_CHAN_GROUPS * 2u * C62_CHAN_PAGE)
/* At the end of the storage partition, after the contacts image. */
#define C62_CHAN_AREA_OFF (0xA0000u - C62_CHAN_AREA_SIZE)
#define C62_CHAN_VERSION 1u

typedef struct {
    c62_channel_prefix_t prefix;
    dvChan_t dv;
    uint8_t identity;
} __attribute__((packed)) c62_chanRec_t;

typedef struct {
    char magic[4];    /* "OCH1" */
    uint32_t seq;     /* higher wins between the two pages */
    uint8_t group;
    uint8_t count;    /* records in the page */
    uint8_t rec_size; /* sizeof(c62_chanRec_t) */
    uint8_t version;  /* C62_CHAN_VERSION */
    uint16_t length;  /* body bytes after the header */
    uint16_t crc;     /* CRC-CCITT of the body */
} __attribute__((packed)) c62_chanHdr_t;

#define C62_CHAN_USED_BYTES 4u

_Static_assert(sizeof(c62_chanHdr_t) == 16, "channel page header size");
_Static_assert(sizeof(c62_chanRec_t) == sizeof(channel_t),
               "a record is a whole channel");
_Static_assert(C62_CHAN_PER_PAGE <= C62_CHAN_USED_BYTES * 8u,
               "used bits of a group");
_Static_assert(sizeof(c62_chanHdr_t) + C62_CHAN_USED_BYTES
                       + C62_CHAN_PER_PAGE * sizeof(c62_chanRec_t)
                   <= C62_CHAN_PAGE,
               "a group fits a page");
_Static_assert(C62_CHAN_GROUPS <= 32u, "dirty bits of the groups");
_Static_assert(C62_CHAN_LEGACY <= C62_CHAN_MAX, "legacy channels fit");

/** Flash access, offsets from the start of the channel area. */
typedef struct {
    int (*read)(void *ctx, uint32_t off, void *buf, size_t len);
    int (*erase)(void *ctx, uint32_t off, size_t len);
    /* len is a multiple of 4, off is 4-aligned */
    int (*write)(void *ctx, uint32_t off, const void *buf, size_t len);
    void *ctx;
} c62_chanFlash_t;

/**
 * Channel pos of the old storage (pos < C62_CHAN_LEGACY), for the first
 * load. @return true and the channel, or false for an empty slot.
 */
typedef bool (*c62_chanLegacy_t)(uint16_t pos, channel_t *ch, void *ctx);

typedef struct {
    uint8_t used[C62_CHAN_MAX / 8u];
    c62_chanRec_t rec[C62_CHAN_MAX];
    uint32_t seq[C62_CHAN_GROUPS];
    int8_t active[C62_CHAN_GROUPS]; /* page in use, -1 none */
    uint32_t dirty;                 /* bit per group */
    bool migrated;                  /* filled from the old storage */
    uint8_t page[C62_CHAN_PAGE];    /* page being written */
} c62_chanArea_t;

/** Records in group g (the last group may be shorter). */
uint8_t c62_chan_group_count(uint8_t g);

/**
 * Read the area, or fill it from the old storage when group 0 has never
 * been written (every group is then dirty).
 */
void c62_chan_area_load(c62_chanArea_t *a, const c62_chanFlash_t *fl,
                        c62_chanLegacy_t legacy, void *lctx);

/**
 * Write the dirty groups, the highest first so that group 0, which marks
 * the area as written, comes last.
 * @return 0, or -1 if a group could not be written (it stays dirty).
 */
int c62_chan_area_flush(c62_chanArea_t *a, const c62_chanFlash_t *fl);

bool c62_chan_area_used(const c62_chanArea_t *a, uint16_t pos);

/** @return 0 and the channel, -1 if pos is empty or out of range. */
int c62_chan_area_get(const c62_chanArea_t *a, uint16_t pos, channel_t *ch);

/** @return 0, -1 out of range. Marks the group dirty if it changed. */
int c62_chan_area_set(c62_chanArea_t *a, uint16_t pos, const channel_t *ch);

/** @return 0, -1 out of range. */
int c62_chan_area_delete(c62_chanArea_t *a, uint16_t pos);

/** Every channel deleted. */
void c62_chan_area_clear(c62_chanArea_t *a);

/** Channels in use. */
uint16_t c62_chan_area_count(const c62_chanArea_t *a);

#ifdef __cplusplus
}
#endif

#endif /* C62_CHAN_AREA_H */
