/*
 * SPDX-FileCopyrightText: Copyright 2020-2026 OpenRTX Contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "psram_alloc.h"
#include <string.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>

/*
 * Codec2 (about 40 KB) and the vocoder encoders (about 50 KB each:
 * D-STAR, AMBE+2, and IMBE for C4FM VW) are kept once created; the
 * spare covers the FFT scratch they allocate beside the objects.
 */
#define POOL_BYTES (224 * 1024)
#define BIG_BYTES  1024

struct blk {
    size_t size;
    unsigned int free;
};

static uint8_t pool[POOL_BYTES]
    __attribute__((section(".psram_section.mbe"), aligned(8)));
static int ready;
static int live;

/* PSRAM is mapped before APPLICATION init. Do not touch it earlier. */
static int arm_pool(void)
{
    live = 1;
    return 0;
}

SYS_INIT(arm_pool, APPLICATION, 99);

void *__real_malloc(size_t size);
void __real_free(void *ptr);
void *__real_calloc(size_t n, size_t size);
void *__real_realloc(void *ptr, size_t size);

static size_t align8(size_t n)
{
    return (n + 7u) & ~(size_t) 7u;
}

static void pool_init(void)
{
    struct blk *head;

    if (ready)
        return;
    head = (struct blk *) pool;
    head->size = POOL_BYTES - sizeof(struct blk);
    head->free = 1;
    ready = 1;
}

static struct blk *next_blk(struct blk *b)
{
    uint8_t *p = (uint8_t *) (b + 1) + b->size;

    if (p >= pool + POOL_BYTES)
        return NULL;
    return (struct blk *) p;
}

static void coalesce(void)
{
    struct blk *b = (struct blk *) pool;

    while (b != NULL) {
        struct blk *n = next_blk(b);

        if (n != NULL && b->free && n->free) {
            b->size += sizeof(struct blk) + n->size;
            continue;
        }
        b = n;
    }
}

void *psram_alloc(size_t size)
{
    struct blk *b;
    unsigned int key;
    size_t need;

    if (!live)
        return NULL;
    if (size == 0)
        size = 1;
    need = align8(size);
    key = irq_lock();
    pool_init();
    for (b = (struct blk *) pool; b != NULL; b = next_blk(b)) {
        if (!b->free || b->size < need)
            continue;
        if (b->size >= need + sizeof(struct blk) + 8u) {
            struct blk *rest;

            rest = (struct blk *) ((uint8_t *) (b + 1) + need);
            rest->size = b->size - need - sizeof(struct blk);
            rest->free = 1;
            b->size = need;
        }
        b->free = 0;
        irq_unlock(key);
        return b + 1;
    }
    irq_unlock(key);
    return NULL;
}

static struct blk *header_of(const void *ptr)
{
    return ((struct blk *) ptr) - 1;
}

void psram_free(void *ptr)
{
    unsigned int key;

    if (!psram_owns(ptr))
        return;
    key = irq_lock();
    header_of(ptr)->free = 1;
    coalesce();
    irq_unlock(key);
}

int psram_owns(const void *ptr)
{
    const uint8_t *p = ptr;

    return p > pool && p < pool + POOL_BYTES;
}

void *__wrap_malloc(size_t size)
{
    void *ptr;

    if (live && size >= BIG_BYTES) {
        ptr = psram_alloc(size);
        if (ptr != NULL)
            return ptr;
    }
    return __real_malloc(size);
}

void __wrap_free(void *ptr)
{
    if (ptr == NULL)
        return;
    if (psram_owns(ptr)) {
        psram_free(ptr);
        return;
    }
    __real_free(ptr);
}

void *__wrap_calloc(size_t n, size_t size)
{
    size_t bytes;
    void *ptr;

    if (n != 0 && size > ((size_t) -1) / n)
        return NULL;
    bytes = n * size;
    if (!live || bytes < BIG_BYTES)
        return __real_calloc(n, size);
    ptr = psram_alloc(bytes);
    if (ptr == NULL)
        return NULL;
    memset(ptr, 0, bytes);
    return ptr;
}

void *__wrap_realloc(void *ptr, size_t size)
{
    struct blk *old;
    void *neu;
    size_t keep;

    if (ptr == NULL)
        return __wrap_malloc(size);
    if (!psram_owns(ptr))
        return __real_realloc(ptr, size);
    if (size == 0) {
        psram_free(ptr);
        return NULL;
    }
    neu = (size >= BIG_BYTES) ? psram_alloc(size) : __real_malloc(size);
    if (neu == NULL)
        return NULL;
    old = header_of(ptr);
    keep = old->size < size ? old->size : size;
    memcpy(neu, ptr, keep);
    psram_free(ptr);
    return neu;
}
